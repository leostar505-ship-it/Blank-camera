#include "frame.h"
#include <cstring>

void FillBlackNV12(uint8_t* data, size_t stride, uint32_t width, uint32_t height)
{
    for (uint32_t row = 0; row < height; row++)
        std::memset(data + stride * row, 16, width);
    uint8_t* chroma = data + stride * height;
    for (uint32_t row = 0; row < height / 2; row++)
        std::memset(chroma + stride * row, 128, width);
}
