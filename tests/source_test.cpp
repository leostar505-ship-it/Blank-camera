#include "common.h"
#include "guids.h"
#include <cstdio>

#define REQUIRE(condition) do { if (!(condition)) { std::printf("failed at line %d\n", __LINE__); return 1; } } while (0)

namespace
{
winrt::com_ptr<IMFMediaEvent> Next(IMFMediaEventGenerator* generator, MediaEventType wanted)
{
    for (;;)
    {
        winrt::com_ptr<IMFMediaEvent> event;
        winrt::check_hresult(generator->GetEvent(0, event.put()));
        MediaEventType type;
        winrt::check_hresult(event->GetType(&type));
        HRESULT status;
        winrt::check_hresult(event->GetStatus(&status));
        winrt::check_hresult(status);
        if (type == wanted) return event;
    }
}
}

int main()
{
    winrt::init_apartment();
    REQUIRE(SUCCEEDED(MFStartup(MF_VERSION)));
    HMODULE library = LoadLibraryW(L"BlackCameraSource.dll");
    REQUIRE(library);
    auto get = reinterpret_cast<HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*)>(GetProcAddress(library, "DllGetClassObject"));
    REQUIRE(get);
    winrt::com_ptr<IClassFactory> factory;
    REQUIRE(SUCCEEDED(get(CLSID_BlackCamera, IID_PPV_ARGS(factory.put()))));
    winrt::com_ptr<IMFActivate> activate;
    REQUIRE(SUCCEEDED(factory->CreateInstance(nullptr, IID_PPV_ARGS(activate.put()))));
    winrt::com_ptr<IMFMediaSource> source;
    REQUIRE(SUCCEEDED(activate->ActivateObject(IID_PPV_ARGS(source.put()))));

    winrt::com_ptr<IMFPresentationDescriptor> presentation;
    REQUIRE(SUCCEEDED(source->CreatePresentationDescriptor(presentation.put())));
    DWORD count = 0;
    REQUIRE(SUCCEEDED(presentation->GetStreamDescriptorCount(&count)));
    REQUIRE(count == 1);
    BOOL selected = FALSE;
    winrt::com_ptr<IMFStreamDescriptor> descriptor;
    REQUIRE(SUCCEEDED(presentation->GetStreamDescriptorByIndex(0, &selected, descriptor.put())));
    REQUIRE(SUCCEEDED(presentation->SelectStream(0)));
    winrt::com_ptr<IMFMediaTypeHandler> handler;
    REQUIRE(SUCCEEDED(descriptor->GetMediaTypeHandler(handler.put())));
    winrt::com_ptr<IMFMediaType> type;
    REQUIRE(SUCCEEDED(handler->GetCurrentMediaType(type.put())));
    GUID subtype;
    REQUIRE(SUCCEEDED(type->GetGUID(MF_MT_SUBTYPE, &subtype)));
    REQUIRE(subtype == MFVideoFormat_NV12);
    UINT32 first = 0, second = 0;
    REQUIRE(SUCCEEDED(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &first, &second)));
    REQUIRE(first == 640 && second == 480);
    REQUIRE(SUCCEEDED(MFGetAttributeRatio(type.get(), MF_MT_FRAME_RATE, &first, &second)));
    REQUIRE(first == 15 && second == 1);

    PROPVARIANT position;
    PropVariantInit(&position);
    for (int round = 0; round < 2; round++)
    {
        REQUIRE(SUCCEEDED(source->Start(presentation.get(), nullptr, &position)));
        auto created = Next(source.get(), round == 0 ? MENewStream : MENewStream);
        PROPVARIANT value;
        PropVariantInit(&value);
        REQUIRE(SUCCEEDED(created->GetValue(&value)));
        winrt::com_ptr<IMFMediaStream> stream;
        REQUIRE(SUCCEEDED(value.punkVal->QueryInterface(IID_PPV_ARGS(stream.put()))));
        PropVariantClear(&value);
        Next(stream.get(), MEStreamStarted);

        LONGLONG previous = 0;
        ULONGLONG began = GetTickCount64();
        for (int index = 0; index < 30; index++)
        {
            REQUIRE(SUCCEEDED(stream->RequestSample(nullptr)));
            auto event = Next(stream.get(), MEMediaSample);
            PROPVARIANT payload;
            PropVariantInit(&payload);
            REQUIRE(SUCCEEDED(event->GetValue(&payload)));
            winrt::com_ptr<IMFSample> sample;
            REQUIRE(SUCCEEDED(payload.punkVal->QueryInterface(IID_PPV_ARGS(sample.put()))));
            PropVariantClear(&payload);
            LONGLONG time = 0;
            REQUIRE(SUCCEEDED(sample->GetSampleTime(&time)));
            REQUIRE(time > previous);
            previous = time;
        }
        ULONGLONG elapsed = GetTickCount64() - began;
        REQUIRE(elapsed > 1500 && elapsed < 5000);
        REQUIRE(SUCCEEDED(source->Stop()));
        Next(stream.get(), MEStreamStopped);
        Next(source.get(), MESourceStopped);
    }

    REQUIRE(SUCCEEDED(source->Shutdown()));
    std::printf("ok\n");
    return 0;
}
