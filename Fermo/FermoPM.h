#pragma once

/** Fermo phase-modulation engine.
 *
 * Self-contained (no iPlug2 dependencies), so it can be unit-tested on its own.
 *
 * - kNumOps operators, routed by a modulation matrix + carrier gains taken from a table of algorithms.
 *   The table is data: going from 2 to 8 operators means changing kNumOps and filling in the table.
 * - The algorithm is a continuous position: between two neighbouring table entries the matrix and the gains are
 *   interpolated, which is the algorithm morph.
 * - Operators are evaluated from the highest index to the lowest. A modulator that has already been computed for the
 *   current sample (higher index) is used with no delay, anything else (feedback, cross feedback) uses the previous sample.
 * - Every operator has self feedback, with the average of the last two outputs in the feedback path, so that high
 *   feedback does not make it oscillate at Nyquist.
 * - The operator network runs at 1x, 2x or 4x the sample rate and is decimated with half-band FIR filters.
 */

#include <algorithm>
#include <array>
#include <cmath>

namespace fermo {

constexpr int kNumOps = 2;
constexpr int kNumAlgorithms = 3;
constexpr double kTwoPi = 6.283185307179586476925286766559;

#pragma mark - Algorithms

struct Algorithm
{
  const char* name;
  double mod[kNumOps][kNumOps]; // mod[i][j]: how much operator j modulates operator i (0..1)
  double out[kNumOps];          // how much operator i is heard
};

// With 2 operators: operator 0 is "Op 1", operator 1 is "Op 2".
// Entries with j > i have no delay, all others use the previous sample.
static const Algorithm kAlgorithms[kNumAlgorithms] = {
  { "Serial 2>1",    {{0., 1.}, {0., 0.}}, {1., 0.} },
  { "Parallel",      {{0., 0.}, {0., 0.}}, {0.7071067811865476, 0.7071067811865476} },
  { "Cross 1<>2",    {{0., 1.}, {1., 0.}}, {0.7071067811865476, 0.7071067811865476} },
};

#pragma mark - Sine table

class SineTable
{
public:
  static constexpr int kSize = 4096;

  static const SineTable& Get()
  {
    static const SineTable table;
    return table;
  }

  /** @param phase in cycles, any value */
  inline double Lookup(double phase) const
  {
    phase -= std::floor(phase);
    const double x = phase * kSize;
    const int i = static_cast<int>(x);
    const double f = x - i;
    return mTable[i] + f * (mTable[i + 1] - mTable[i]);
  }

private:
  SineTable()
  {
    for (int i = 0; i <= kSize; i++)
      mTable[i] = std::sin(kTwoPi * i / kSize);
  }

  std::array<double, kSize + 1> mTable;
};

#pragma mark - Half-band decimator

/** Halves the sample rate. Symmetric Kaiser-windowed half-band FIR: half of the taps are zero and are not computed. */
class HalfbandDecimator
{
public:
  /** @param halfLength the filter has 2 * halfLength + 1 taps. Must be odd
   *  @param beta Kaiser window parameter: 7 is about 70dB of attenuation, 9 about 90dB */
  void Design(int halfLength, double beta)
  {
    const int M = halfLength;
    std::array<double, 2 * kMaxHalfLength + 1> h {};
    double sum = 0.;

    for (int k = -M; k <= M; k++)
    {
      double v = 0.;

      if (k == 0)
        v = 0.5;
      else if (std::abs(k) % 2 == 1)
        v = 0.5 * std::sin(kTwoPi / 4. * k) / (kTwoPi / 4. * k);

      const double r = static_cast<double>(k) / M;
      v *= BesselI0(beta * std::sqrt(std::max(0., 1. - r * r))) / BesselI0(beta);
      h[k + M] = v;
      sum += v;
    }

    mNumTaps = 0;

    for (int n = 0; n <= 2 * M; n++)
    {
      if (h[n] != 0.)
      {
        mCoeffs[mNumTaps] = h[n] / sum; // unity gain at DC
        mDelays[mNumTaps] = n;
        mNumTaps++;
      }
    }

    Clear();
  }

  void Clear()
  {
    mBuf.fill(0.);
    mPos = 0;
  }

  /** Takes two input samples, returns one output sample */
  inline double Process(double a, double b)
  {
    Push(a);
    Push(b);
    double y = 0.;

    for (int t = 0; t < mNumTaps; t++)
      y += mCoeffs[t] * mBuf[(mPos + mDelays[t]) & kMask];

    return y;
  }

private:
  static constexpr int kMaxHalfLength = 63;
  static constexpr int kRing = 256;
  static constexpr int kMask = kRing - 1;

  inline void Push(double x)
  {
    mPos = (mPos - 1) & kMask;
    mBuf[mPos] = x;
  }

  static double BesselI0(double x)
  {
    double sum = 1., term = 1.;
    const double q = x * x * 0.25;

    for (int k = 1; k < 50; k++)
    {
      term *= q / (static_cast<double>(k) * k);
      sum += term;
    }

    return sum;
  }

  std::array<double, kRing> mBuf {};
  std::array<double, kMaxHalfLength + 2> mCoeffs {};
  std::array<int, kMaxHalfLength + 2> mDelays {};
  int mNumTaps = 0;
  int mPos = 0;
};

#pragma mark - Parameters

/** What the UI sets, read by every voice. Plain values: they are written on a parameter change and read at the start
 * of the audio block, as the rest of the plug-in does. */
struct PMParams
{
  double algorithm = 0.;          // position in the algorithm table, 0 .. kNumAlgorithms - 1
  double ratio[kNumOps] = {1., 2.}; // frequency ratio of each operator
  double index = 1.;              // modulation index, in radians
  double feedback[kNumOps] = {};  // self feedback, in cycles of phase
  int oversample = 2;             // 1, 2 or 4

  /** Ratio from the coarse and fine controls: coarse 0 means 0.5, fine is in cents */
  static double MakeRatio(int coarse, double cents)
  {
    return (coarse <= 0 ? 0.5 : static_cast<double>(coarse)) * std::pow(2., cents / 1200.);
  }
};

#pragma mark - Engine

class PMEngine
{
public:
  PMEngine()
  {
    mDecShort.Design(11, 7.);
    mDecLong.Design(31, 9.);
    ClearState();
  }

  void SetSampleRate(double sampleRate)
  {
    mSampleRate = sampleRate;
    mSmoothCoeff = 1. - std::exp(-1. / (kSmoothTimeSeconds * sampleRate));
  }

  /** @param snap jump to the new values instead of gliding to them (when a note starts) */
  void SetParams(const PMParams& p, bool snap = false)
  {
    mTarget = p;
    mTarget.algorithm = std::min(std::max(mTarget.algorithm, 0.), static_cast<double>(kNumAlgorithms - 1));

    if (mTarget.oversample != 1 && mTarget.oversample != 2 && mTarget.oversample != 4)
      mTarget.oversample = 2;

    if (mTarget.oversample != mOversample)
    {
      mOversample = mTarget.oversample;
      mDecShort.Clear();
      mDecLong.Clear();
    }

    if (snap)
      mCurrent = mTarget;
  }

  /** Restarts the phase of every operator (note on) */
  void ResetPhases()
  {
    mPhase.fill(0.);
  }

  /** Silences the engine */
  void Reset()
  {
    ClearState();
    mCurrent = mTarget;
  }

  /** Makes one output sample.
   * @param freq the frequency of the note in Hz
   * @param env the level of each operator, from its envelope: it scales what the operator sounds like as a carrier
   * and its depth as a modulator
   * @param extraIndex added to the modulation index, in radians (the MPE timbre dimension) */
  inline double Tick(double freq, const std::array<double, kNumOps>& env, double extraIndex = 0.)
  {
    const double c = mSmoothCoeff;
    mCurrent.algorithm += c * (mTarget.algorithm - mCurrent.algorithm);
    mCurrent.index += c * (mTarget.index - mCurrent.index);

    for (int i = 0; i < kNumOps; i++)
    {
      mCurrent.ratio[i] += c * (mTarget.ratio[i] - mCurrent.ratio[i]);
      mCurrent.feedback[i] += c * (mTarget.feedback[i] - mCurrent.feedback[i]);
    }

    // interpolate the algorithm
    int a0 = static_cast<int>(mCurrent.algorithm);

    if (a0 > kNumAlgorithms - 2)
      a0 = kNumAlgorithms - 2;

    const double f = mCurrent.algorithm - a0;
    const Algorithm& A = kAlgorithms[a0];
    const Algorithm& B = kAlgorithms[a0 + 1];
    double mod[kNumOps][kNumOps];
    double out[kNumOps];

    for (int i = 0; i < kNumOps; i++)
    {
      out[i] = A.out[i] + f * (B.out[i] - A.out[i]);

      for (int j = 0; j < kNumOps; j++)
        mod[i][j] = A.mod[i][j] + f * (B.mod[i][j] - A.mod[i][j]);
    }

    const double indexCycles = std::max(0., mCurrent.index + extraIndex) / kTwoPi;
    const double osRate = mSampleRate * mOversample;
    double inc[kNumOps];

    for (int i = 0; i < kNumOps; i++)
      inc[i] = freq * mCurrent.ratio[i] / osRate;

    const SineTable& sine = SineTable::Get();
    std::array<double, 4> mixed {};

    for (int k = 0; k < mOversample; k++)
    {
      std::array<double, kNumOps> cur {};

      for (int i = kNumOps - 1; i >= 0; i--)
      {
        double m = 0.;

        for (int j = 0; j < kNumOps; j++)
          m += mod[i][j] * (j > i ? cur[j] : mY1[j]);

        const double fb = mCurrent.feedback[i] * 0.5 * (mY1[i] + mY2[i]);

        mPhase[i] += inc[i];
        mPhase[i] -= std::floor(mPhase[i]);
        cur[i] = sine.Lookup(mPhase[i] + m * indexCycles + fb) * env[i];
      }

      double s = 0.;

      for (int i = 0; i < kNumOps; i++)
        s += out[i] * cur[i];

      mixed[k] = s;
      mY2 = mY1;
      mY1 = cur;
    }

    switch (mOversample)
    {
      case 4:
      {
        const double a = mDecShort.Process(mixed[0], mixed[1]);
        const double b = mDecShort.Process(mixed[2], mixed[3]);
        return mDecLong.Process(a, b);
      }
      case 2:
        return mDecLong.Process(mixed[0], mixed[1]);
      default:
        return mixed[0];
    }
  }

private:
  static constexpr double kSmoothTimeSeconds = 0.005;

  void ClearState()
  {
    mPhase.fill(0.);
    mY1.fill(0.);
    mY2.fill(0.);
    mDecShort.Clear();
    mDecLong.Clear();
  }

  double mSampleRate = 44100.;
  double mSmoothCoeff = 0.005;
  int mOversample = 2;
  PMParams mTarget;
  PMParams mCurrent;
  std::array<double, kNumOps> mPhase {};
  std::array<double, kNumOps> mY1 {};
  std::array<double, kNumOps> mY2 {};
  HalfbandDecimator mDecShort; // 4x -> 2x
  HalfbandDecimator mDecLong;  // 2x -> 1x
};

} // namespace fermo
