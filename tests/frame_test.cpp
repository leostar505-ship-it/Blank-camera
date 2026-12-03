#include "frame.h"
#include <cstdio>
#include <vector>

int main()
{
    const size_t stride = 704;
    std::vector<uint8_t> data(stride * 720, 7);
    FillBlackNV12(data.data(), stride, 640, 480);
    for (size_t row = 0; row < 720; row++)
        for (size_t column = 0; column < stride; column++)
        {
            uint8_t expected = column >= 640 ? 7 : row < 480 ? 16 : 128;
            if (data[row * stride + column] != expected)
            {
                std::printf("row %zu column %zu\n", row, column);
                return 1;
            }
        }
    return 0;
}
