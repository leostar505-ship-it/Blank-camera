#include "source.h"
#include "frame.h"
#include "guids.h"
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace winrt
{
template <> inline bool is_guid_of<IMFMediaSourceEx>(guid const& id) noexcept
{
    return is_guid_of<IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator>(id);
}

template <> inline bool is_guid_of<IMFMediaStream2>(guid const& id) noexcept
{
    return is_guid_of<IMFMediaStream2, IMFMediaStream, IMFMediaEventGenerator>(id);
}

template <> inline bool is_guid_of<IMFActivate>(guid const& id) noexcept
{
    return is_guid_of<IMFActivate, IMFAttributes>(id);
}
}

namespace
{
constexpr UINT32 Width = 640;
constexpr UINT32 Height = 480;
constexpr UINT32 FrameRate = 15;
constexpr LONGLONG FrameDuration = 10000000 / FrameRate;

HRESULT NotFound()
{
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

struct Stream : winrt::implements<Stream, IMFMediaStream2, IKsControl>
{
    std::mutex lock;
    std::condition_variable wake;
    std::deque<winrt::com_ptr<IUnknown>> requests;
    std::thread worker;
    bool stopping = false;
    MF_STREAM_STATE state = MF_STREAM_STATE_STOPPED;
    winrt::com_ptr<IMFMediaEventQueue> queue;
    winrt::com_ptr<IMFMediaSource> source;
    winrt::com_ptr<IMFStreamDescriptor> descriptor;
    winrt::com_ptr<IMFAttributes> attributes;
    winrt::com_ptr<IMFVideoSampleAllocatorEx> allocator;
    winrt::com_ptr<IMFMediaType> mediaType;

    ~Stream()
    {
        StopWorker();
    }

    HRESULT Initialize(IMFMediaSource* owner)
    {
        source.copy_from(owner);
        CHECK(MFCreateAttributes(attributes.put(), 4));
        CHECK(attributes->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE));
        CHECK(attributes->SetUINT32(MF_DEVICESTREAM_STREAM_ID, 0));
        CHECK(attributes->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1));
        CHECK(attributes->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color));
        CHECK(MFCreateEventQueue(queue.put()));

        winrt::com_ptr<IMFMediaType> type;
        CHECK(MFCreateMediaType(type.put()));
        CHECK(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        CHECK(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
        CHECK(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
        CHECK(type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
        CHECK(MFSetAttributeSize(type.get(), MF_MT_FRAME_SIZE, Width, Height));
        CHECK(type->SetUINT32(MF_MT_DEFAULT_STRIDE, Width));
        CHECK(MFSetAttributeRatio(type.get(), MF_MT_FRAME_RATE, FrameRate, 1));
        CHECK(MFSetAttributeRatio(type.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
        CHECK(type->SetUINT32(MF_MT_AVG_BITRATE, Width * Height * 12 * FrameRate));

        IMFMediaType* types[] = { type.get() };
        CHECK(MFCreateStreamDescriptor(0, 1, types, descriptor.put()));
        winrt::com_ptr<IMFMediaTypeHandler> handler;
        CHECK(descriptor->GetMediaTypeHandler(handler.put()));
        return handler->SetCurrentMediaType(type.get());
    }

    HRESULT SetAllocator(IUnknown* value)
    {
        std::lock_guard guard(lock);
        allocator = nullptr;
        return value->QueryInterface(IID_PPV_ARGS(allocator.put()));
    }

    HRESULT Start(IMFMediaType* type)
    {
        StopWorker();
        std::lock_guard guard(lock);
        if (!queue) return MF_E_SHUTDOWN;
        if (type) mediaType.copy_from(type);
        if (!allocator) CHECK(MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(allocator.put())));
        CHECK(allocator->InitializeSampleAllocator(10, mediaType.get()));
        state = MF_STREAM_STATE_RUNNING;
        stopping = false;
        worker = std::thread([this] { Deliver(); });
        return queue->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr);
    }

    HRESULT Stop()
    {
        StopWorker();
        std::lock_guard guard(lock);
        if (!queue) return MF_E_SHUTDOWN;
        if (allocator) allocator->UninitializeSampleAllocator();
        state = MF_STREAM_STATE_STOPPED;
        return queue->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
    }

    void Shutdown()
    {
        StopWorker();
        std::lock_guard guard(lock);
        if (queue) queue->Shutdown();
        queue = nullptr;
        source = nullptr;
        descriptor = nullptr;
        allocator = nullptr;
        state = MF_STREAM_STATE_STOPPED;
    }

    void StopWorker()
    {
        {
            std::lock_guard guard(lock);
            stopping = true;
            requests.clear();
        }
        wake.notify_all();
        if (worker.joinable()) worker.join();
    }

    void Deliver()
    {
        auto next = std::chrono::steady_clock::now();
        std::unique_lock guard(lock);
        while (!stopping)
        {
            wake.wait(guard, [this] { return stopping || (!requests.empty() && state == MF_STREAM_STATE_RUNNING); });
            if (wake.wait_until(guard, next, [this] { return stopping; })) break;
            if (requests.empty() || state != MF_STREAM_STATE_RUNNING) continue;
            auto token = requests.front();
            requests.pop_front();
            next = std::chrono::steady_clock::now() + std::chrono::microseconds(FrameDuration / 10);
            HRESULT result = Emit(token.get());
            if (result == MF_E_SAMPLEALLOCATOR_EMPTY)
                requests.push_front(token);
            else if (FAILED(result) && queue)
                queue->QueueEventParamVar(MEError, GUID_NULL, result, nullptr);
        }
    }

    HRESULT Emit(IUnknown* token)
    {
        winrt::com_ptr<IMFSample> sample;
        CHECK(allocator->AllocateSample(sample.put()));
        winrt::com_ptr<IMFMediaBuffer> buffer;
        CHECK(sample->GetBufferByIndex(0, buffer.put()));
        auto surface = buffer.try_as<IMF2DBuffer2>();
        if (!surface) return E_NOINTERFACE;
        BYTE* line = nullptr;
        BYTE* start = nullptr;
        LONG pitch = 0;
        DWORD length = 0;
        CHECK(surface->Lock2DSize(MF2DBuffer_LockFlags_Write, &line, &pitch, &start, &length));
        FillBlackNV12(line, static_cast<size_t>(pitch), Width, Height);
        CHECK(surface->Unlock2D());
        DWORD contiguous = 0;
        CHECK(surface->GetContiguousLength(&contiguous));
        CHECK(buffer->SetCurrentLength(contiguous));
        CHECK(sample->SetSampleTime(MFGetSystemTime()));
        CHECK(sample->SetSampleDuration(FrameDuration));
        if (token) CHECK(sample->SetUnknown(MFSampleExtension_Token, token));
        return queue->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.get());
    }

    winrt::com_ptr<IMFMediaEventQueue> Queue()
    {
        std::lock_guard guard(lock);
        return queue;
    }

    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* context) noexcept override
    {
        auto events = Queue();
        return events ? events->BeginGetEvent(callback, context) : MF_E_SHUTDOWN;
    }

    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) noexcept override
    {
        auto events = Queue();
        return events ? events->EndGetEvent(result, event) : MF_E_SHUTDOWN;
    }

    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) noexcept override
    {
        auto events = Queue();
        return events ? events->GetEvent(flags, event) : MF_E_SHUTDOWN;
    }

    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT* value) noexcept override
    {
        auto events = Queue();
        return events ? events->QueueEventParamVar(type, extended, status, value) : MF_E_SHUTDOWN;
    }

    STDMETHODIMP GetMediaSource(IMFMediaSource** result) noexcept override
    {
        if (!result) return E_POINTER;
        std::lock_guard guard(lock);
        if (!source) return MF_E_SHUTDOWN;
        source.copy_to(result);
        return S_OK;
    }

    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** result) noexcept override
    {
        if (!result) return E_POINTER;
        std::lock_guard guard(lock);
        if (!descriptor) return MF_E_SHUTDOWN;
        descriptor.copy_to(result);
        return S_OK;
    }

    STDMETHODIMP RequestSample(IUnknown* token) noexcept override
    {
        {
            std::lock_guard guard(lock);
            if (!queue) return MF_E_SHUTDOWN;
            if (state == MF_STREAM_STATE_STOPPED) return MF_E_MEDIA_SOURCE_WRONGSTATE;
            winrt::com_ptr<IUnknown> held;
            held.copy_from(token);
            requests.push_back(held);
        }
        wake.notify_all();
        return S_OK;
    }

    STDMETHODIMP SetStreamState(MF_STREAM_STATE value) noexcept override
    {
        MF_STREAM_STATE current;
        GetStreamState(&current);
        if (current == value) return S_OK;
        if (value == MF_STREAM_STATE_STOPPED) return Stop();
        if (value == MF_STREAM_STATE_PAUSED)
        {
            if (current != MF_STREAM_STATE_RUNNING) return MF_E_INVALID_STATE_TRANSITION;
            std::lock_guard guard(lock);
            state = value;
            return S_OK;
        }
        if (current == MF_STREAM_STATE_PAUSED)
        {
            {
                std::lock_guard guard(lock);
                state = value;
            }
            wake.notify_all();
            return S_OK;
        }
        return Start(nullptr);
    }

    STDMETHODIMP GetStreamState(MF_STREAM_STATE* value) noexcept override
    {
        if (!value) return E_POINTER;
        std::lock_guard guard(lock);
        *value = state;
        return S_OK;
    }

    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) noexcept override { return NotFound(); }
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) noexcept override { return NotFound(); }
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) noexcept override { return NotFound(); }
};

struct Source : winrt::implements<Source, IMFMediaSourceEx, IMFGetService, IKsControl, IMFSampleAllocatorControl>
{
    std::recursive_mutex lock;
    winrt::com_ptr<Stream> stream;
    winrt::com_ptr<IMFMediaEventQueue> queue;
    winrt::com_ptr<IMFPresentationDescriptor> descriptor;
    winrt::com_ptr<IMFAttributes> attributes;

    HRESULT Initialize(IMFAttributes* inherited)
    {
        CHECK(MFCreateAttributes(attributes.put(), 4));
        CHECK(inherited->CopyAllItems(attributes.get()));

        winrt::com_ptr<IMFSensorProfileCollection> profiles;
        CHECK(MFCreateSensorProfileCollection(profiles.put()));
        winrt::com_ptr<IMFSensorProfile> profile;
        CHECK(MFCreateSensorProfile(KSCAMERAPROFILE_Legacy, 0, nullptr, profile.put()));
        CHECK(profile->AddProfileFilter(0, L"((RES==;FRT<=30,1;SUT==))"));
        CHECK(profiles->AddProfile(profile.get()));
        CHECK(attributes->SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, profiles.get()));

        stream = winrt::make_self<Stream>();
        CHECK(stream->Initialize(this));
        winrt::com_ptr<IMFStreamDescriptor> streamDescriptor;
        CHECK(stream->GetStreamDescriptor(streamDescriptor.put()));
        IMFStreamDescriptor* descriptors[] = { streamDescriptor.get() };
        CHECK(MFCreatePresentationDescriptor(1, descriptors, descriptor.put()));
        return MFCreateEventQueue(queue.put());
    }

    winrt::com_ptr<IMFMediaEventQueue> Queue()
    {
        std::lock_guard guard(lock);
        return queue;
    }

    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* context) noexcept override
    {
        auto events = Queue();
        return events ? events->BeginGetEvent(callback, context) : MF_E_SHUTDOWN;
    }

    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) noexcept override
    {
        auto events = Queue();
        return events ? events->EndGetEvent(result, event) : MF_E_SHUTDOWN;
    }

    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) noexcept override
    {
        auto events = Queue();
        return events ? events->GetEvent(flags, event) : MF_E_SHUTDOWN;
    }

    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT* value) noexcept override
    {
        auto events = Queue();
        return events ? events->QueueEventParamVar(type, extended, status, value) : MF_E_SHUTDOWN;
    }

    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** result) noexcept override
    {
        if (!result) return E_POINTER;
        std::lock_guard guard(lock);
        return descriptor ? descriptor->Clone(result) : MF_E_SHUTDOWN;
    }

    STDMETHODIMP GetCharacteristics(DWORD* value) noexcept override
    {
        if (!value) return E_POINTER;
        *value = MFMEDIASOURCE_IS_LIVE;
        return S_OK;
    }

    STDMETHODIMP Pause() noexcept override
    {
        return MF_E_INVALID_STATE_TRANSITION;
    }

    STDMETHODIMP Shutdown() noexcept override
    {
        std::lock_guard guard(lock);
        if (!queue) return MF_E_SHUTDOWN;
        queue->Shutdown();
        queue = nullptr;
        stream->Shutdown();
        descriptor = nullptr;
        return S_OK;
    }

    STDMETHODIMP Start(IMFPresentationDescriptor* requested, const GUID* format, const PROPVARIANT* position) noexcept override
    {
        if (!requested || !position) return E_POINTER;
        if (format && *format != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;
        std::lock_guard guard(lock);
        if (!queue) return MF_E_SHUTDOWN;

        BOOL selected = FALSE;
        winrt::com_ptr<IMFStreamDescriptor> streamDescriptor;
        CHECK(requested->GetStreamDescriptorByIndex(0, &selected, streamDescriptor.put()));
        MF_STREAM_STATE state;
        CHECK(stream->GetStreamState(&state));
        if (selected)
        {
            CHECK(descriptor->SelectStream(0));
            winrt::com_ptr<IUnknown> unknown;
            CHECK(stream->QueryInterface(IID_PPV_ARGS(unknown.put())));
            CHECK(queue->QueueEventParamUnk(state == MF_STREAM_STATE_STOPPED ? MENewStream : MEUpdatedStream, GUID_NULL, S_OK, unknown.get()));
            winrt::com_ptr<IMFMediaTypeHandler> handler;
            CHECK(streamDescriptor->GetMediaTypeHandler(handler.put()));
            winrt::com_ptr<IMFMediaType> type;
            CHECK(handler->GetCurrentMediaType(type.put()));
            CHECK(stream->Start(type.get()));
        }
        else
        {
            CHECK(descriptor->DeselectStream(0));
            if (state != MF_STREAM_STATE_STOPPED) CHECK(stream->Stop());
        }

        PROPVARIANT time;
        CHECK(InitPropVariantFromInt64(MFGetSystemTime(), &time));
        return queue->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &time);
    }

    STDMETHODIMP Stop() noexcept override
    {
        std::lock_guard guard(lock);
        if (!queue) return MF_E_SHUTDOWN;
        MF_STREAM_STATE state;
        CHECK(stream->GetStreamState(&state));
        if (state != MF_STREAM_STATE_STOPPED) CHECK(stream->Stop());
        CHECK(descriptor->DeselectStream(0));
        PROPVARIANT time;
        CHECK(InitPropVariantFromInt64(MFGetSystemTime(), &time));
        return queue->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, &time);
    }

    STDMETHODIMP GetSourceAttributes(IMFAttributes** result) noexcept override
    {
        if (!result) return E_POINTER;
        attributes.copy_to(result);
        return S_OK;
    }

    STDMETHODIMP GetStreamAttributes(DWORD id, IMFAttributes** result) noexcept override
    {
        if (!result) return E_POINTER;
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        stream->attributes.copy_to(result);
        return S_OK;
    }

    STDMETHODIMP SetD3DManager(IUnknown*) noexcept override { return S_OK; }

    STDMETHODIMP GetService(REFGUID, REFIID, LPVOID*) noexcept override { return MF_E_UNSUPPORTED_SERVICE; }

    STDMETHODIMP SetDefaultAllocator(DWORD id, IUnknown* allocator) noexcept override
    {
        if (!allocator) return E_POINTER;
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        return stream->SetAllocator(allocator);
    }

    STDMETHODIMP GetAllocatorUsage(DWORD id, DWORD* input, MFSampleAllocatorUsage* usage) noexcept override
    {
        if (!input || !usage) return E_POINTER;
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        *input = id;
        *usage = MFSampleAllocatorUsage_UsesProvidedAllocator;
        return S_OK;
    }

    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) noexcept override { return NotFound(); }
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) noexcept override { return NotFound(); }
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) noexcept override { return NotFound(); }
};

struct Activator : winrt::implements<Activator, IMFActivate>
{
    winrt::com_ptr<IMFAttributes> attributes;
    winrt::com_ptr<Source> source;

    HRESULT Initialize()
    {
        CHECK(MFCreateAttributes(attributes.put(), 2));
        CHECK(attributes->SetUINT32(MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES, 1));
        return attributes->SetGUID(MFT_TRANSFORM_CLSID_Attribute, CLSID_BlackCamera);
    }

    STDMETHODIMP ActivateObject(REFIID riid, void** result) noexcept override
    {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (!source)
        {
            auto created = winrt::make_self<Source>();
            CHECK(created->Initialize(this));
            source = created;
        }
        return source->QueryInterface(riid, result);
    }

    STDMETHODIMP ShutdownObject() noexcept override { return S_OK; }

    STDMETHODIMP DetachObject() noexcept override
    {
        source = nullptr;
        return S_OK;
    }

    STDMETHODIMP GetItem(REFGUID a, PROPVARIANT* b) noexcept override { return attributes->GetItem(a, b); }
    STDMETHODIMP GetItemType(REFGUID a, MF_ATTRIBUTE_TYPE* b) noexcept override { return attributes->GetItemType(a, b); }
    STDMETHODIMP CompareItem(REFGUID a, REFPROPVARIANT b, BOOL* c) noexcept override { return attributes->CompareItem(a, b, c); }
    STDMETHODIMP Compare(IMFAttributes* a, MF_ATTRIBUTES_MATCH_TYPE b, BOOL* c) noexcept override { return attributes->Compare(a, b, c); }
    STDMETHODIMP GetUINT32(REFGUID a, UINT32* b) noexcept override { return attributes->GetUINT32(a, b); }
    STDMETHODIMP GetUINT64(REFGUID a, UINT64* b) noexcept override { return attributes->GetUINT64(a, b); }
    STDMETHODIMP GetDouble(REFGUID a, double* b) noexcept override { return attributes->GetDouble(a, b); }
    STDMETHODIMP GetGUID(REFGUID a, GUID* b) noexcept override { return attributes->GetGUID(a, b); }
    STDMETHODIMP GetStringLength(REFGUID a, UINT32* b) noexcept override { return attributes->GetStringLength(a, b); }
    STDMETHODIMP GetString(REFGUID a, LPWSTR b, UINT32 c, UINT32* d) noexcept override { return attributes->GetString(a, b, c, d); }
    STDMETHODIMP GetAllocatedString(REFGUID a, LPWSTR* b, UINT32* c) noexcept override { return attributes->GetAllocatedString(a, b, c); }
    STDMETHODIMP GetBlobSize(REFGUID a, UINT32* b) noexcept override { return attributes->GetBlobSize(a, b); }
    STDMETHODIMP GetBlob(REFGUID a, UINT8* b, UINT32 c, UINT32* d) noexcept override { return attributes->GetBlob(a, b, c, d); }
    STDMETHODIMP GetAllocatedBlob(REFGUID a, UINT8** b, UINT32* c) noexcept override { return attributes->GetAllocatedBlob(a, b, c); }
    STDMETHODIMP GetUnknown(REFGUID a, REFIID b, LPVOID* c) noexcept override { return attributes->GetUnknown(a, b, c); }
    STDMETHODIMP SetItem(REFGUID a, REFPROPVARIANT b) noexcept override { return attributes->SetItem(a, b); }
    STDMETHODIMP DeleteItem(REFGUID a) noexcept override { return attributes->DeleteItem(a); }
    STDMETHODIMP DeleteAllItems() noexcept override { return attributes->DeleteAllItems(); }
    STDMETHODIMP SetUINT32(REFGUID a, UINT32 b) noexcept override { return attributes->SetUINT32(a, b); }
    STDMETHODIMP SetUINT64(REFGUID a, UINT64 b) noexcept override { return attributes->SetUINT64(a, b); }
    STDMETHODIMP SetDouble(REFGUID a, double b) noexcept override { return attributes->SetDouble(a, b); }
    STDMETHODIMP SetGUID(REFGUID a, REFGUID b) noexcept override { return attributes->SetGUID(a, b); }
    STDMETHODIMP SetString(REFGUID a, LPCWSTR b) noexcept override { return attributes->SetString(a, b); }
    STDMETHODIMP SetBlob(REFGUID a, const UINT8* b, UINT32 c) noexcept override { return attributes->SetBlob(a, b, c); }
    STDMETHODIMP SetUnknown(REFGUID a, IUnknown* b) noexcept override { return attributes->SetUnknown(a, b); }
    STDMETHODIMP LockStore() noexcept override { return attributes->LockStore(); }
    STDMETHODIMP UnlockStore() noexcept override { return attributes->UnlockStore(); }
    STDMETHODIMP GetCount(UINT32* a) noexcept override { return attributes->GetCount(a); }
    STDMETHODIMP GetItemByIndex(UINT32 a, GUID* b, PROPVARIANT* c) noexcept override { return attributes->GetItemByIndex(a, b, c); }
    STDMETHODIMP CopyAllItems(IMFAttributes* a) noexcept override { return attributes->CopyAllItems(a); }
};
}

HRESULT CreateBlackCameraActivator(REFIID riid, void** result)
{
    auto activator = winrt::make_self<Activator>();
    CHECK(activator->Initialize());
    return activator->QueryInterface(riid, result);
}
