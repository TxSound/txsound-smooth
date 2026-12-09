// Fft.h — FFT compleja radix-2, sin dependencias (para que el núcleo DSP
// se pueda probar fuera del plugin). Tamaños potencia de 2.
#pragma once
#include <cmath>
#include <complex>
#include <vector>

namespace txsm
{
using Cpx = std::complex<float>;
inline constexpr double kPi = 3.14159265358979323846;

class Fft
{
public:
    void prepare (int n)
    {
        size = n;
        int bits = 0;
        while ((1 << bits) < n) ++bits;
        rev.resize ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev[(size_t) i] = r;
        }
        tw.resize ((size_t) n / 2);
        for (int i = 0; i < n / 2; ++i)
            tw[(size_t) i] = std::polar (1.0f, (float) (-2.0 * kPi * i / n));
    }

    int getSize() const { return size; }

    // inverse = true -> transformada inversa SIN normalizar
    void transform (Cpx* d, bool inverse) const
    {
        const int n = size;
        for (int i = 0; i < n; ++i)
            if (i < rev[(size_t) i]) std::swap (d[i], d[rev[(size_t) i]]);

        for (int len = 2; len <= n; len <<= 1)
        {
            const int half = len / 2, step = n / len;
            for (int i = 0; i < n; i += len)
                for (int j = 0; j < half; ++j)
                {
                    Cpx w = tw[(size_t) (j * step)];
                    if (inverse) w = std::conj (w);
                    const Cpx u = d[i + j], v = d[i + j + half] * w;
                    d[i + j] = u + v;
                    d[i + j + half] = u - v;
                }
        }
    }

private:
    int size = 0;
    std::vector<int> rev;
    std::vector<Cpx> tw;
};
} // namespace txsm
