// THROWAWAY SPIKE - not product code. Renders four "sound mutation" candidates over test sources into WAV files
// plus an index.html with players, so they can be auditioned side by side:
//   1 freqshift  : Bode frequency shifter (+feedback) and ring modulator
//   2 formant    : formant shift independent of pitch (Signalsmith Stretch)
//   3 resonator  : bank of tuned resonators excited by the input (scale / chord / bell)
//   4 spectral   : STFT freeze, smear, warp, robot, whisper, sparse, scramble
// Usage: mutation_spike [outDir] [extra.wav ...]   (extra clips: 16/24-bit PCM or 32-bit float, any rate, mixed to mono)
#include "signalsmith-stretch.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Buf = std::vector<float>;
constexpr double SR = 44100.0;
constexpr double PI = 3.14159265358979323846;

// ---------------------------------------------------------------- wav io
static void writeWav(const fs::path& p, const Buf& x)
{
    std::ofstream f(p, std::ios::binary);
    auto w32 = [&](uint32_t v) { f.write((char*) &v, 4); };
    auto w16 = [&](uint16_t v) { f.write((char*) &v, 2); };
    const uint32_t bytes = (uint32_t) x.size() * 2;
    f.write("RIFF", 4); w32(36 + bytes); f.write("WAVEfmt ", 8); w32(16); w16(1); w16(1);
    w32((uint32_t) SR); w32((uint32_t) SR * 2); w16(2); w16(16); f.write("data", 4); w32(bytes);
    for (float s : x) { auto v = (int16_t) std::lround(std::clamp(s, -1.0f, 1.0f) * 32767.0f); f.write((char*) &v, 2); }
}

static bool readWav(const fs::path& p, Buf& out)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::vector<char> d((std::istreambuf_iterator<char>(f)), {});
    if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) != 0) return false;
    uint16_t fmt = 0, ch = 1, bits = 16; uint32_t rate = 44100; size_t pos = 12, dataPos = 0, dataLen = 0;
    while (pos + 8 <= d.size())
    {
        uint32_t len; std::memcpy(&len, &d[pos + 4], 4);
        if (!std::memcmp(&d[pos], "fmt ", 4)) { std::memcpy(&fmt, &d[pos + 8], 2); std::memcpy(&ch, &d[pos + 10], 2);
            std::memcpy(&rate, &d[pos + 12], 4); std::memcpy(&bits, &d[pos + 22], 2); }
        if (!std::memcmp(&d[pos], "data", 4)) { dataPos = pos + 8; dataLen = std::min<size_t>(len, d.size() - dataPos); break; }
        pos += 8 + len + (len & 1);
    }
    if (!dataPos || ch < 1) return false;
    const size_t bps = bits / 8, frames = dataLen / (bps * ch);
    Buf mono(frames);
    for (size_t i = 0; i < frames; ++i)
    {
        double s = 0;
        for (int c = 0; c < ch; ++c)
        {
            const char* q = &d[dataPos + (i * ch + c) * bps];
            if (fmt == 3 && bits == 32) { float v; std::memcpy(&v, q, 4); s += v; }
            else if (bits == 16) { int16_t v; std::memcpy(&v, q, 2); s += v / 32768.0; }
            else if (bits == 24) { int32_t v = (uint8_t) q[0] | ((uint8_t) q[1] << 8) | ((int8_t) q[2] << 16); s += v / 8388608.0; }
            else return false;
        }
        mono[i] = (float) (s / ch);
    }
    // naive linear resample to 44.1k
    if (rate != 44100)
    {
        Buf r((size_t) (mono.size() * 44100.0 / rate));
        for (size_t i = 0; i < r.size(); ++i)
        {
            const double t = i * (double) rate / 44100.0; const size_t a = (size_t) t; const double fr = t - a;
            r[i] = (float) (mono[a] * (1 - fr) + mono[std::min(a + 1, mono.size() - 1)] * fr);
        }
        mono = std::move(r);
    }
    if (mono.size() > (size_t) (SR * 12)) mono.resize((size_t) (SR * 12));
    out = std::move(mono);
    return true;
}

// ---------------------------------------------------------------- helpers
struct Biquad
{
    double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void bandpass(double f, double q)
    {
        const double w = 2 * PI * f / SR, al = std::sin(w) / (2 * q), a0 = 1 + al;
        b0 = al / a0; b1 = 0; b2 = -al / a0; a1 = -2 * std::cos(w) / a0; a2 = (1 - al) / a0;
    }
    void lowpass(double f, double q = .707)
    {
        const double w = 2 * PI * f / SR, al = std::sin(w) / (2 * q), c = std::cos(w), a0 = 1 + al;
        b0 = (1 - c) / 2 / a0; b1 = (1 - c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    void highpass(double f, double q = .707)
    {
        const double w = 2 * PI * f / SR, al = std::sin(w) / (2 * q), c = std::cos(w), a0 = 1 + al;
        b0 = (1 + c) / 2 / a0; b1 = -(1 + c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    float tick(float x)
    {
        const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return (float) y;
    }
};

static double rms(const Buf& x)
{
    double s = 0; for (float v : x) s += (double) v * v; return std::sqrt(s / std::max<size_t>(1, x.size()));
}
static void normalise(Buf& x)
{
    float pk = 0; for (float v : x) pk = std::max(pk, std::abs(v));
    if (pk > 1e-9f) { const float g = .89f / pk; for (float& v : x) v *= g; }
}
static double midi(double n) { return 440.0 * std::pow(2.0, (n - 69) / 12.0); }

// ---------------------------------------------------------------- sources
static Buf srcVoice()
{
    Buf out((size_t) (SR * 6));
    const double vow[4][3] = { { 700, 1220, 2600 }, { 530, 1840, 2480 }, { 570, 840, 2410 }, { 300, 2290, 3010 } };
    Biquad f[3], lp; lp.lowpass(5000);
    double ph = 0;
    for (size_t i = 0; i < out.size(); ++i)
    {
        const double t = i / SR, seg = t / .75, idx = std::floor(seg), fr = seg - idx;
        const auto& a = vow[(int) idx % 4]; const auto& b = vow[((int) idx + 1) % 4];
        const double mix = std::clamp((fr - .6) / .4, 0.0, 1.0);
        if ((i & 31) == 0) for (int k = 0; k < 3; ++k) f[k].bandpass(a[k] + (b[k] - a[k]) * mix, 7);
        const double f0 = 120 + 40 * std::sin(t * .9) + 15 * t / 6 * 6;
        ph += f0 / SR; ph -= std::floor(ph);
        const float src = (float) (2 * ph - 1) * (float) (.6 + .4 * std::sin(2 * PI * 5.2 * t)) ;
        float v = f[0].tick(src) * 1.0f + f[1].tick(src) * .8f + f[2].tick(src) * .5f;
        const double env = std::min(1.0, t * 20) * std::min(1.0, (6 - t) * 6) * (.65 + .35 * std::sin(2 * PI * 1.333 * t));
        out[i] = lp.tick(v) * (float) env;
    }
    return out;
}

static Buf srcDrums()
{
    Buf out((size_t) (SR * 4)); std::mt19937 rng(7); std::uniform_real_distribution<float> nd(-1, 1);
    const double step = 60.0 / 120 / 4 * SR;
    auto kick = [&](size_t at) { double ph = 0; for (size_t n = 0; n < 9000 && at + n < out.size(); ++n)
        { const double t = n / SR; ph += (45 + 120 * std::exp(-t * 35)) / SR; out[at + n] += (float) (std::sin(2 * PI * ph) * std::exp(-t * 9)); } };
    auto snare = [&](size_t at) { Biquad hp; hp.highpass(1500); for (size_t n = 0; n < 9000 && at + n < out.size(); ++n)
        { const double t = n / SR; out[at + n] += (float) ((hp.tick(nd(rng)) * .8 + std::sin(2 * PI * 190 * t) * .5) * std::exp(-t * 18)) ; } };
    auto hat = [&](size_t at) { Biquad hp; hp.highpass(7000); for (size_t n = 0; n < 3000 && at + n < out.size(); ++n)
        { const double t = n / SR; out[at + n] += hp.tick(nd(rng)) * .35f * (float) std::exp(-t * 60); } };
    for (int s = 0; s < 32; ++s)
    {
        const size_t at = (size_t) (s * step); if (at >= out.size()) break;
        const int m = s % 16;
        if (m == 0 || m == 6 || m == 10) kick(at);
        if (m == 4 || m == 12) snare(at);
        if (s % 2 == 0) hat(at);
    }
    return out;
}

static Buf srcPluck()
{
    Buf out((size_t) (SR * 5)); std::mt19937 rng(3); std::uniform_real_distribution<float> nd(-1, 1);
    const int notes[] = { 45, 52, 57, 60, 64, 57, 52, 48, 55, 59, 64, 67 };
    for (int n = 0; n < 12; ++n)
    {
        const size_t at = (size_t) (n * .4 * SR); const int len = (int) (SR / midi(notes[n]));
        Buf d(len); for (float& v : d) v = nd(rng); int p = 0; float prev = 0;
        for (size_t i = at; i < out.size() && i < at + (size_t) (SR * 1.6); ++i)
        { const float y = d[p]; out[i] += y * .5f; d[p] = .4975f * (y + prev); prev = y; p = (p + 1) % len; }
    }
    return out;
}

static Buf srcPad()
{
    Buf out((size_t) (SR * 5)); const int chord[] = { 48, 55, 59, 62, 67 }; Biquad lp;
    for (size_t i = 0; i < out.size(); ++i)
    {
        const double t = i / SR; if ((i & 63) == 0) lp.lowpass(500 + 1500 * (.5 + .5 * std::sin(t * 1.1)));
        double s = 0;
        for (int c = 0; c < 5; ++c) for (int d = -1; d <= 1; d += 2)
        { double ph = std::fmod(midi(chord[c]) * (1 + d * .0035) * t + c * .13, 1.0); s += (2 * ph - 1) * .12; }
        out[i] = lp.tick((float) s) * (float) std::min(1.0, std::min(t * 2, (5 - t) * 2));
    }
    return out;
}

// ---------------------------------------------------------------- 1. frequency shifter / ring mod
struct ShiftParams { double hz = 0; double feedback = 0; double ringHz = 0; double mix = 1; };

static Buf freqShift(const Buf& in, const ShiftParams& p)
{
    constexpr int N = 511, half = N / 2; // odd-length Hilbert FIR
    std::vector<double> h(N, 0.0);
    for (int n = 0; n < N; ++n)
    {
        const int k = n - half;
        if (k & 1) { const double win = .42 - .5 * std::cos(2 * PI * n / (N - 1)) + .08 * std::cos(4 * PI * n / (N - 1));
            h[n] = 2.0 / (PI * k) * win; }
    }
    Buf out(in.size()); std::vector<double> ring(N, 0.0); int pos = 0; double ph = 0, fb = 0, rph = 0;
    for (size_t i = 0; i < in.size(); ++i)
    {
        const double x = in[i] + p.feedback * fb;
        ring[pos] = x;
        double im = 0; for (int n = 0; n < N; ++n) im += h[n] * ring[(pos - n + N * 2) % N];
        const double re = ring[(pos - half + N) % N];
        pos = (pos + 1) % N;
        ph += p.hz / SR; ph -= std::floor(ph);
        double y = p.hz != 0 ? re * std::cos(2 * PI * ph) - im * std::sin(2 * PI * ph) : re;
        if (p.ringHz > 0) { rph += p.ringHz / SR; rph -= std::floor(rph); y = re * std::sin(2 * PI * rph); }
        fb = std::tanh(y);
        out[i] = (float) (y * p.mix + re * (1 - p.mix));
    }
    return out;
}

// ---------------------------------------------------------------- 2. formant mutant
struct FormantParams { double pitch = 0, formant = 0; bool compensate = false; };

static Buf formantMutate(const Buf& in, const FormantParams& p)
{
    signalsmith::stretch::SignalsmithStretch<float> st;
    st.presetDefault(1, (float) SR);
    st.setTransposeSemitones((float) p.pitch);
    st.setFormantSemitones((float) p.formant, p.compensate);
    st.setFormantBase(0);
    const int lat = st.inputLatency() + st.outputLatency();
    Buf padded = in; padded.resize(in.size() + lat, 0.0f);
    Buf out(padded.size());
    const int block = 512;
    for (size_t s = 0; s < padded.size(); s += block)
    {
        const int n = (int) std::min<size_t>(block, padded.size() - s);
        float* inp[1] = { padded.data() + s }; float* outp[1] = { out.data() + s };
        st.process(inp, n, outp, n);
    }
    Buf r(in.size()); for (size_t i = 0; i < r.size(); ++i) r[i] = out[i + lat];
    return r;
}

// ---------------------------------------------------------------- 3. resonator bank
struct ResPartial { double ratio, level; };
struct ResParams { std::vector<double> notes; std::vector<ResPartial> partials{ { 1, 1 } }; double decay = 1.0; double spread = 0; double dry = .15; };

static Buf resonate(const Buf& in, const ResParams& p)
{
    struct Res { double g, a1, a2, y1 = 0, y2 = 0, level; };
    std::vector<Res> bank; std::mt19937 rng(11); std::uniform_real_distribution<double> ud(-1, 1);
    for (double n : p.notes)
        for (auto& pt : p.partials)
        {
            const double f = midi(n) * pt.ratio * std::pow(2.0, ud(rng) * p.spread / 1200.0);
            if (f > SR * .45) continue;
            const double t60 = p.decay / (1 + .6 * (pt.ratio - 1)), r = std::exp(-6.908 / (t60 * SR)), w = 2 * PI * f / SR;
            Res rs; rs.a1 = 2 * r * std::cos(w); rs.a2 = -r * r;
            rs.g = (1 - r) * std::sqrt(1 + r * r - 2 * r * std::cos(2 * w)); rs.level = pt.level;
            bank.push_back(rs);
        }
    Buf out(in.size() + (size_t) (SR * p.decay * 1.2), 0.0f);
    for (size_t i = 0; i < out.size(); ++i)
    {
        const double x = i < in.size() ? in[i] : 0.0; double acc = 0;
        for (auto& r : bank) { const double y = r.g * x + r.a1 * r.y1 + r.a2 * r.y2; r.y2 = r.y1; r.y1 = y; acc += y * r.level; }
        out[i] = (float) acc;
    }
    // match wet loudness to the dry input before mixing so the dry control is meaningful
    const double wr = rms(out), dr = rms(in);
    if (wr > 1e-9) for (float& v : out) v *= (float) (dr / wr * .9);
    for (size_t i = 0; i < in.size(); ++i) out[i] += in[i] * (float) p.dry;
    return out;
}

// ---------------------------------------------------------------- 4. spectral mutation
enum class Spec { smear, freeze, warp, robot, whisper, sparse, scramble };
struct SpecParams { Spec mode = Spec::smear; double amount = .9; int period = 0; };

static void fft(std::vector<std::complex<double>>& a, bool inv)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) { size_t bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(a[i], a[j]); }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = 2 * PI / len * (inv ? 1 : -1); const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w(1);
            for (size_t j = 0; j < len / 2; ++j)
            { auto u = a[i + j], v = a[i + j + len / 2] * w; a[i + j] = u + v; a[i + j + len / 2] = u - v; w *= wl; }
        }
    }
    if (inv) for (auto& v : a) v /= (double) n;
}

static Buf spectral(const Buf& in, const SpecParams& p)
{
    constexpr int N = 2048, H = 512, B = N / 2 + 1;
    std::vector<double> win(N); for (int i = 0; i < N; ++i) win[i] = .5 - .5 * std::cos(2 * PI * i / N);
    const size_t total = in.size() + N * 2 + (size_t) (SR * .6); Buf out(total, 0.0f), x(total, 0.0f);
    std::copy(in.begin(), in.end(), x.begin() + N / 2);
    std::mt19937 rng(5); std::uniform_real_distribution<double> ud(0, 2 * PI);
    std::vector<double> held(B, 0.0), acc(B, 0.0), frozenMag(B, 0.0), mag(B), ph(B), om(B), perm(B);
    for (int k = 0; k < B; ++k) om[k] = 2 * PI * k * H / N;
    std::vector<int> map(B); for (int k = 0; k < B; ++k) map[k] = k;
    std::vector<std::complex<double>> fr(N);
    bool frozen = false; double freezeFade = 0;
    int frame = 0;
    for (size_t s = 0; s + N <= total; s += H, ++frame)
    {
        for (int i = 0; i < N; ++i) fr[i] = x[s + i] * win[i];
        fft(fr, false);
        for (int k = 0; k < B; ++k) { mag[k] = std::abs(fr[k]); ph[k] = std::arg(fr[k]); }
        std::vector<double> om2(B), ph2(B);
        switch (p.mode)
        {
            case Spec::smear: // peak-hold with decay, phases carried on bin-centre advance when not refreshed
                for (int k = 0; k < B; ++k)
                {
                    if (mag[k] >= held[k] * p.amount) { held[k] = mag[k]; acc[k] = ph[k]; }
                    else { held[k] *= p.amount; acc[k] += om[k]; }
                    om2[k] = held[k]; ph2[k] = acc[k];
                }
                break;
            case Spec::freeze: // capture every `period` frames then hold as a pad (random phase = no pitch beating)
            {
                const bool trigger = p.period > 0 && frame % p.period == 0;
                if (trigger) { frozenMag = mag; frozen = true; freezeFade = 0; }
                freezeFade = std::min(1.0, freezeFade + .25);
                for (int k = 0; k < B; ++k)
                {
                    const double wet = frozen ? frozenMag[k] * freezeFade : 0.0;
                    om2[k] = wet + mag[k] * (frozen ? (1 - freezeFade) * (trigger ? 1 : 0) : 1);
                    ph2[k] = frozen ? (acc[k] += om[k] + ud(rng) * .15) : ph[k];
                }
                break;
            }
            case Spec::warp: // move every bin to k*ratio, remainder smeared lightly
            {
                std::fill(om2.begin(), om2.end(), 0.0);
                for (int k = 0; k < B; ++k)
                {
                    const int d = (int) std::lround(k * p.amount);
                    if (d >= 0 && d < B && mag[k] > om2[d]) { om2[d] = mag[k]; ph2[d] = ph[k] * p.amount; }
                }
                break;
            }
            case Spec::robot: om2 = mag; std::fill(ph2.begin(), ph2.end(), 0.0); break;
            case Spec::whisper: om2 = mag; for (int k = 0; k < B; ++k) ph2[k] = ud(rng); break;
            case Spec::sparse: // keep the loudest N bins per frame
            {
                std::vector<double> sorted(mag); const int keep = std::max(1, (int) p.amount);
                std::nth_element(sorted.begin(), sorted.begin() + keep, sorted.end(), std::greater<double>());
                const double thr = sorted[keep];
                for (int k = 0; k < B; ++k) { om2[k] = mag[k] > thr ? mag[k] : 0.0; ph2[k] = ph[k]; }
                break;
            }
            case Spec::scramble: // swap bins inside small groups, reshuffled every few frames
            {
                if (frame % std::max(1, p.period) == 0)
                    for (int k = 0; k < B; k += 6) { std::vector<int> g; for (int j = 0; j < 6 && k + j < B; ++j) g.push_back(k + j);
                        std::shuffle(g.begin(), g.end(), rng); for (size_t j = 0; j < g.size(); ++j) map[k + (int) j] = g[j]; }
                for (int k = 0; k < B; ++k) { om2[k] = mag[map[k]]; ph2[k] = ph[map[k]]; }
                break;
            }
        }
        for (int k = 0; k < B; ++k) fr[k] = std::polar(om2[k], ph2[k]);
        for (int k = 1; k < N / 2; ++k) fr[N - k] = std::conj(fr[k]);
        fr[0] = fr[0].real(); fr[N / 2] = fr[N / 2].real();
        fft(fr, true);
        for (int i = 0; i < N; ++i) out[s + i] += (float) (fr[i].real() * win[i] / 1.5);
    }
    Buf r(in.size() + (size_t) (SR * .5)); for (size_t i = 0; i < r.size(); ++i) r[i] = out[i + N / 2];
    return r;
}

#include "extra.h"

// ---------------------------------------------------------------- driver
struct Preset { std::string name; std::function<Buf(const Buf&)> run; };

static std::vector<std::pair<std::string, std::vector<Preset>>> effects()
{
    std::vector<std::pair<std::string, std::vector<Preset>>> e;
    {
        std::vector<Preset> v;
        auto add = [&](const char* n, ShiftParams p) { v.push_back({ n, [p](const Buf& b) { return freqShift(b, p); } }); };
        add("up_50Hz", { 50 }); add("down_30Hz", { -30 }); add("up_200Hz", { 200 });
        add("barberpole_up_20Hz_fb70", { 20, .7 }); add("barberpole_down_8Hz_fb85", { -8, .85 });
        add("ring_30Hz", { 0, 0, 30 }); add("ring_440Hz", { 0, 0, 440 }); add("ring_1200Hz", { 0, 0, 1200 });
        e.push_back({ "1_freqshift", v });
    }
    {
        std::vector<Preset> v;
        auto add = [&](const char* n, FormantParams p) { v.push_back({ n, [p](const Buf& b) { return formantMutate(b, p); } }); };
        add("giant_formant-7", { 0, -7 }); add("small_formant+9", { 0, 9 }); add("insect_formant+14", { 0, 14 });
        add("demon_pitch-12_formant+12comp", { -12, 12, true }); add("fairy_pitch+7_formant-7", { 7, -7 });
        add("pitch-5_keep_formant", { -5, 0 }); add("pitch+12_formant+12", { 12, 12 });
        e.push_back({ "2_formant", v });
    }
    {
        std::vector<Preset> v;
        auto add = [&](const char* n, ResParams p) { v.push_back({ n, [p](const Buf& b) { return resonate(b, p); } }); };
        add("Am7_chord_short", { { 45, 52, 57, 60, 64, 67 }, { { 1, 1 }, { 2, .6 }, { 3, .3 } }, .35, 4, .15 });
        add("Am7_chord_long", { { 45, 52, 57, 60, 64, 67 }, { { 1, 1 }, { 2, .6 }, { 3, .3 } }, 2.2, 4, .12 });
        add("Aminor_pentatonic_wide", { { 33, 36, 38, 40, 43, 45, 48, 50, 52, 55, 57, 60, 62, 64, 67, 69 }, { { 1, 1 } }, .9, 6, .15 });
        add("bell_inharmonic", { { 57, 64 }, { { 1, 1 }, { 2.76, .7 }, { 5.40, .5 }, { 8.93, .35 }, { 13.3, .2 } }, 2.5, 3, .1 });
        add("kalimba_tight", { { 57, 60, 64, 69, 72, 76 }, { { 1, 1 }, { 4, .25 } }, .6, 2, .2 });
        add("drone_fifths_very_long", { { 33, 40, 45, 52, 57 }, { { 1, 1 }, { 2, .5 }, { 3, .35 } }, 5.0, 8, .05 });
        e.push_back({ "3_resonator", v });
    }
    {
        std::vector<Preset> v;
        auto add = [&](const char* n, SpecParams p) { v.push_back({ n, [p](const Buf& b) { return spectral(b, p); } }); };
        add("smear_short_0.90", { Spec::smear, .90 }); add("smear_long_0.97", { Spec::smear, .97 }); add("smear_huge_0.995", { Spec::smear, .995 });
        add("freeze_every_1s", { Spec::freeze, 0, 86 }); add("freeze_every_2.5s", { Spec::freeze, 0, 215 });
        add("warp_x0.7_down", { Spec::warp, .7 }); add("warp_x1.5_up", { Spec::warp, 1.5 }); add("warp_x2.3_up", { Spec::warp, 2.3 });
        add("robot_zero_phase", { Spec::robot }); add("whisper_random_phase", { Spec::whisper });
        add("sparse_keep_12_bins", { Spec::sparse, 12 }); add("sparse_keep_40_bins", { Spec::sparse, 40 });
        add("scramble_slow", { Spec::scramble, 0, 16 }); add("scramble_fast", { Spec::scramble, 0, 1 });
        e.push_back({ "4_spectral", v });
    }
    {
        std::vector<Preset> v;
        for (const char* kind : { "hiss", "vowel", "bell", "room" })
        {
            auto dn = makeDonor(kind); const std::string k = kind;
            v.push_back({ k + "_envelope_100", [dn](const Buf& b) { return donorImprint(b, *dn, 1.0, 0.0); } });
            v.push_back({ k + "_envelope_60", [dn](const Buf& b) { return donorImprint(b, *dn, .6, 0.0); } });
            v.push_back({ k + "_env100_texture60", [dn](const Buf& b) { return donorImprint(b, *dn, 1.0, .6); } });
        }
        e.push_back({ "5_donor", v });
    }
    {
        std::vector<Preset> v;
        auto add = [&](const char* n, double rate, bool keep) { v.push_back({ n, [=](const Buf& b) { return spectralDrift(b, rate, keep); } }); };
        add("drift_fast_0.15", .15, false); add("drift_slow_0.04", .04, false); add("drift_glacial_0.01", .01, false);
        add("drift_slow_keep_dynamics", .04, true); add("drift_glacial_keep_dynamics", .01, true);
        e.push_back({ "6_drift", v });
    }
    {
        std::vector<Preset> v;
        for (const char* kind : { "room", "glass", "steel_tube", "metal_plate", "plate_reversed", "water", "speaker_cone" })
        {
            auto ir = std::make_shared<Buf>(irMaterial(kind));
            v.push_back({ std::string(kind) + (std::string(kind) == "room" ? "_REFERENCE_normal_reverb" : ""), [ir](const Buf& b) { return convolveFFT(b, *ir); } });
        }
        e.push_back({ "7_convolver", v });
    }
    return e;
}

int main(int argc, char** argv)
{
    const fs::path outDir = argc > 1 ? argv[1] : "out";
    fs::create_directories(outDir);
    std::vector<std::pair<std::string, Buf>> sources = { { "voice", srcVoice() }, { "drums", srcDrums() }, { "pluck", srcPluck() }, { "pad", srcPad() } };
    for (int i = 2; i < argc; ++i)
    {
        Buf b; if (readWav(argv[i], b)) sources.push_back({ fs::path(argv[i]).stem().string(), std::move(b) });
        else std::printf("could not read %s\n", argv[i]);
    }

    std::ofstream html(outDir / "index.html");
    html << "<!doctype html><meta charset=utf-8><title>MELTIT mutation spike</title>"
            "<style>body{font:14px system-ui;background:#16130f;color:#e8dfcf;margin:24px;max-width:1100px}"
            "h2{color:#e6a24a;margin-top:34px}h3{margin:22px 0 4px;color:#c9bba0}table{border-collapse:collapse}"
            "td{padding:3px 12px 3px 0}audio{height:30px;vertical-align:middle}</style>"
            "<h1>MELTIT sound mutation spike</h1><p>Every clip is loudness-matched to its dry source. Listen to DRY first.</p>";

    const auto fx = effects();
    for (auto& [sname, src] : sources)
    {
        Buf dry = src; normalise(dry); writeWav(outDir / (sname + "__0_dry.wav"), dry);
        html << "<h2>Source: " << sname << "</h2><table><tr><td>DRY</td><td><audio controls preload=none src=\"" << sname << "__0_dry.wav\"></audio></td></tr></table>";
        const double dryRms = rms(src);
        for (auto& [ename, presets] : fx)
        {
            html << "<h3>" << ename << "</h3><table>";
            for (auto& pr : presets)
            {
                Buf o = pr.run(src);
                const double r = rms(o); if (r > 1e-9) { const float g = (float) (dryRms / r); for (float& v : o) v *= g; }
                normalise(o);
                const std::string file = sname + "__" + ename + "__" + pr.name + ".wav";
                writeWav(outDir / file, o);
                html << "<tr><td>" << pr.name << "</td><td><audio controls preload=none src=\"" << file << "\"></audio></td></tr>";
                std::printf("%s\n", file.c_str());
            }
            html << "</table>";
        }
    }
    std::printf("done -> %s\n", (outDir / "index.html").string().c_str());
}
