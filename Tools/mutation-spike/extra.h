// Spike additions, included from main.cpp after fft(), rms(), midi() and Biquad:
//   5 donor    : Donor Imprint (cepstral envelope / texture of a built-in donor sound imposed on the input)
//   6 drift    : Spectral Drift (output spectrum slowly chases the input spectrum)
//   7 convolver: Material Convolver (convolution with non-room impulses: glass, tube, plate, water, cone)
#pragma once
using Spectrum = std::vector<double>;

// Generic STFT harness: fn(frame, magnitude, phase) edits the spectrum in place.
static Buf stftApply(const Buf& in, const std::function<void(int, Spectrum&, Spectrum&)>& fn)
{
    constexpr int N = 2048, H = 512, B = N / 2 + 1;
    std::vector<double> win(N); for (int i = 0; i < N; ++i) win[i] = .5 - .5 * std::cos(2 * PI * i / N);
    const size_t total = in.size() + N * 2 + (size_t) (SR * .6);
    Buf out(total, 0.0f), x(total, 0.0f); std::copy(in.begin(), in.end(), x.begin() + N / 2);
    std::vector<std::complex<double>> fr(N); Spectrum mag(B), ph(B); int frame = 0;
    for (size_t s = 0; s + N <= total; s += H, ++frame)
    {
        for (int i = 0; i < N; ++i) fr[i] = x[s + i] * win[i];
        fft(fr, false);
        for (int k = 0; k < B; ++k) { mag[k] = std::abs(fr[k]); ph[k] = std::arg(fr[k]); }
        fn(frame, mag, ph);
        for (int k = 0; k < B; ++k) fr[k] = std::polar(mag[k], ph[k]);
        for (int k = 1; k < N / 2; ++k) fr[N - k] = std::conj(fr[k]);
        fr[0] = fr[0].real(); fr[N / 2] = fr[N / 2].real();
        fft(fr, true);
        for (int i = 0; i < N; ++i) out[s + i] += (float) (fr[i].real() * win[i] / 1.5);
    }
    Buf r(in.size()); for (size_t i = 0; i < r.size(); ++i) r[i] = out[i + N / 2];
    return r;
}

// Smooth spectral envelope through the cepstrum (low-quefrency lifter).
static Spectrum cepEnvelope(const Spectrum& mag, int lifter)
{
    const int N = (int) (mag.size() - 1) * 2; std::vector<std::complex<double>> a(N);
    for (int k = 0; k <= N / 2; ++k) a[k] = std::log(mag[k] + 1e-7);
    for (int k = 1; k < N / 2; ++k) a[N - k] = a[k];
    fft(a, true);
    for (int n = 0; n < N; ++n) if (n > lifter && n < N - lifter) a[n] = 0;
    fft(a, false);
    Spectrum e(mag.size()); for (size_t k = 0; k < e.size(); ++k) e[k] = std::exp(a[k].real());
    return e;
}

// ---- 5. donors + imprint
struct Donor { std::vector<Spectrum> mag, env; };

static Buf donorSound(const std::string& kind)
{
    Buf d((size_t) (SR * 3)); std::mt19937 rng(21); std::uniform_real_distribution<float> nd(-1, 1);
    Biquad a, b, c, lp;
    if (kind == "hiss") lp.lowpass(6500, .5);
    if (kind == "room") lp.lowpass(1400, .6);
    if (kind == "vowel") { a.bandpass(700, 7); b.bandpass(1220, 7); c.bandpass(2600, 7); }
    double ph = 0;
    for (size_t i = 0; i < d.size(); ++i)
    {
        const double t = i / SR; float v = 0;
        if (kind == "hiss") v = lp.tick(nd(rng)) * (float) (.8 + .2 * std::sin(2 * PI * .7 * t)); // tape hiss, slow wobble
        else if (kind == "room") v = lp.tick(nd(rng));
        else if (kind == "vowel") { ph += 130.0 / SR; ph -= std::floor(ph); const float s = (float) (2 * ph - 1);
            v = a.tick(s) + .8f * b.tick(s) + .5f * c.tick(s); }
        else if (kind == "bell") { const double r[] = { 1, 2.76, 5.40, 8.93, 13.3 }; const double l[] = { 1, .7, .5, .35, .2 };
            for (int p = 0; p < 5; ++p) v += (float) (l[p] * std::sin(2 * PI * 440 * r[p] * t) * (.7 + .3 * std::sin(2 * PI * (.5 + p * .13) * t))); }
        d[i] = v;
    }
    return d;
}

static std::shared_ptr<Donor> makeDonor(const std::string& kind)
{
    auto dn = std::make_shared<Donor>(); const Buf d = donorSound(kind);
    stftApply(d, [&](int, Spectrum& m, Spectrum&) { dn->mag.push_back(m); dn->env.push_back(cepEnvelope(m, 40)); });
    return dn;
}

static Buf donorImprint(const Buf& in, const Donor& dn, double envAmt, double texAmt)
{
    return stftApply(in, [&](int f, Spectrum& mag, Spectrum&) {
        const auto& dm = dn.mag[(size_t) f % dn.mag.size()]; const auto& de = dn.env[(size_t) f % dn.env.size()];
        const auto ein = cepEnvelope(mag, 40);
        for (size_t k = 0; k < mag.size(); ++k)
        {
            const double fineIn = mag[k] / (ein[k] + 1e-9), fineDon = dm[k] / (de[k] + 1e-9);
            const double fine = std::pow(fineIn + 1e-9, 1 - texAmt) * std::pow(fineDon + 1e-9, texAmt);
            mag[k] = fine * std::pow(ein[k] + 1e-9, 1 - envAmt) * std::pow(de[k] + 1e-9, envAmt);
        }
    });
}

// ---- 6. spectral drift
static Buf spectralDrift(const Buf& in, double rate, bool keepLoudness)
{
    Spectrum O; bool init = false;
    return stftApply(in, [&](int, Spectrum& mag, Spectrum&) {
        if (!init) { O = mag; init = true; }
        double ei = 0, eo = 0;
        for (size_t k = 0; k < mag.size(); ++k)
        { O[k] = std::exp(std::log(O[k] + 1e-9) * (1 - rate) + std::log(mag[k] + 1e-9) * rate); ei += mag[k] * mag[k]; eo += O[k] * O[k]; }
        const double g = keepLoudness && eo > 1e-12 ? std::sqrt(ei / eo) : 1.0;
        for (size_t k = 0; k < mag.size(); ++k) mag[k] = O[k] * g;
    });
}

// ---- 7. material convolver
static Buf irMaterial(const std::string& kind)
{
    std::mt19937 rng(99); std::uniform_real_distribution<double> ud(0, 1); std::normal_distribution<double> nrm(0, 1);
    Buf ir((size_t) (SR * 2));
    auto addMode = [&](double f, double amp, double t60, double ph0 = 0)
    { const double r = 6.908 / (t60 * SR), w = 2 * PI * f / SR;
      for (size_t i = 0; i < ir.size(); ++i) ir[i] += (float) (amp * std::sin(w * i + ph0) * std::exp(-r * i)); };
    if (kind == "room") { Biquad lp; lp.lowpass(5000); for (size_t i = 0; i < ir.size(); ++i) ir[i] = lp.tick((float) nrm(rng)) * (float) std::exp(-3.5 * i / SR); }
    else if (kind == "glass") { const double r[] = { 1, 2.32, 4.25, 6.63, 9.38 }; for (double q : r) addMode(1800 * q, 1.0 / std::sqrt(q), 1.6 / std::sqrt(q)); }
    else if (kind == "steel_tube") { for (int n = 1; n < 40; n += 2) if (220.0 * n < 12000) addMode(220.0 * n, 1.0 / n, .9);
        for (int i = 0; i < 220; ++i) ir[i] += (float) (nrm(rng) * .3 * (1 - i / 220.0)); }
    else if (kind == "metal_plate" || kind == "plate_reversed")
    { for (int m = 0; m < 250; ++m) addMode(150 * std::pow(60.0, ud(rng)), nrm(rng) * .25, .4 + 1.2 * ud(rng), ud(rng) * 6.28);
      if (kind == "plate_reversed") std::reverse(ir.begin(), ir.end()); }
    else if (kind == "water")
    { for (int b = 0; b < 70; ++b) { const size_t at = (size_t) (ud(rng) * SR * 1.4); const double f0 = 400 + 900 * ud(rng), amp = .3 + ud(rng);
        for (size_t n = 0; n < 4000 && at + n < ir.size(); ++n) { const double t = n / SR, f = f0 * (1 + 25 * t);
            ir[at + n] += (float) (amp * std::sin(2 * PI * f * t) * std::exp(-t * 90)); } } }
    else if (kind == "speaker_cone")
    { Biquad lo, mid; lo.bandpass(90, 8); mid.bandpass(1100, 3);
      for (size_t i = 0; i < (size_t) (SR * .4); ++i) { const float x = i == 0 ? 1.0f : 0.0f; ir[i] = lo.tick(x) * 3.0f + mid.tick(x) * 1.5f; } }
    double e = 0; for (float v : ir) e += (double) v * v;
    if (e > 0) { const float g = (float) (1.0 / std::sqrt(e)); for (float& v : ir) v *= g; }
    return ir;
}

static Buf convolveFFT(const Buf& in, const Buf& ir)
{
    size_t n = 1; while (n < in.size() + ir.size()) n <<= 1;
    std::vector<std::complex<double>> a(n), b(n);
    for (size_t i = 0; i < in.size(); ++i) a[i] = in[i];
    for (size_t i = 0; i < ir.size(); ++i) b[i] = ir[i];
    fft(a, false); fft(b, false); for (size_t i = 0; i < n; ++i) a[i] *= b[i]; fft(a, true);
    Buf out(in.size() + ir.size() / 2); for (size_t i = 0; i < out.size(); ++i) out[i] = (float) a[i].real();
    return out;
}
