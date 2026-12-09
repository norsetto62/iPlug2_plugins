#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

class Arpeggiator {
public:
    static constexpr int kMaxNotes = 128;
    static constexpr int kMaxOctaves = 8;
    static constexpr int kMaxPoolSize = kMaxNotes * kMaxOctaves;
    static constexpr int kMaxEuclideanSteps = 64;

    enum class Mode : int {
        Up = 0,
        Order,
        Down,
        UpDown,
        PedalLow,
        Random,
        Markov,
        NumModes
    };

    struct StepResult {
        int note = -1;            // -1 when no note is triggered (empty pool or gated off)
        double swingDelaySec = 0.0; // signed: added to the base step duration to get the next interval
        bool hasNote = false;
        bool poolEmpty = false;   // true only when there are no held/latched notes at all
    };

    Arpeggiator() {
        SetEuclidean(mEuclideanPulses, mEuclideanSteps, mEuclideanRotation, mEuclideanEnabled);
    }

    // Number of physically held keys (deduplicated). Use this instead of a separate counter.
    int GetActiveKeyCount() const { return mActiveKeyCount; }

    void ResetIndices() {
        mStepIndex = 0;
        mNoteIndex = 0;
        mMarkovIdx = 0;
    }

    void SetMode(Mode newMode) {
        if (mMode != newMode) {
            mMode = newMode;
            ResetIndices();
        }
    }

    void SetOctaves(int octaves) {
        mOctaves = std::clamp(octaves, 1, kMaxOctaves);
    }

    void SetSwing(double swing) {
        mSwing = std::clamp(swing, 0.0, 0.75);
    }

    void SetLatch(bool enabled) {
        if (mLatch == enabled) {
            return;
        }
        mLatch = enabled;

        if (mLatch) {
            // Turning latch ON: seed the latched list from keys currently held,
            // so the pool doesn't go empty until the next key press.
            mLatchedCount = 0;
            for (int i = 0; i < mHeldCount; ++i) {
                AddUniqueToList(mLatchedNotes, mLatchedCount, mHeldNotes[i]);
            }
            if (mLatchedCount == 0) {
                ResetIndices();
            }
        }
        else {
            // Turning latch OFF: keep only physically pressed keys (preserving press order)
            // and move them back into the held list.
            mHeldCount = 0;
            for (int i = 0; i < mLatchedCount; ++i) {
                const int note = mLatchedNotes[i];
                if (note >= 0 && note < kMaxNotes && mActiveKeys[note]) {
                    AddUniqueToList(mHeldNotes, mHeldCount, note);
                }
            }
            mLatchedCount = 0;
            if (mHeldCount == 0) {
                ResetIndices();
            }
        }
    }

    void NoteOn(int note) {
        if (note < 0 || note >= kMaxNotes) {
            return;
        }

        if (mLatch) {
            if (mActiveKeyCount == 0) {
                mLatchedCount = 0;
                ResetIndices();
            }
            AddActiveKey(note);
            AddUniqueToList(mLatchedNotes, mLatchedCount, note);
        }
        else {
            AddActiveKey(note);
            AddUniqueToList(mHeldNotes, mHeldCount, note);
        }
    }

    void NoteOff(int note) {
        if (note < 0 || note >= kMaxNotes) {
            return;
        }

        RemoveActiveKey(note);
        RemoveFromList(mHeldNotes, mHeldCount, note);

        if (!mLatch && mHeldCount == 0) {
            ResetIndices();
        }
    }

    void Clear() {
        mHeldCount = 0;
        mLatchedCount = 0;
        mActiveKeyCount = 0;
        mActiveKeys.fill(false);
        ResetIndices();
    }

    // Uses fixed buffers (no heap allocs)
    void SetEuclidean(int pulses, int steps, int rotation = 0, bool enabled = true) {
        mEuclideanSteps = std::clamp(steps, 1, kMaxEuclideanSteps);
        mEuclideanPulses = std::clamp(pulses, 0, mEuclideanSteps);
        mEuclideanRotation = rotation;
        mEuclideanEnabled = enabled;

        std::array<uint8_t, kMaxEuclideanSteps> basePat{};
        const int patLen = GenerateEuclideanPattern(mEuclideanPulses, mEuclideanSteps, basePat);
        mEuclideanPatternLen = patLen;

        if (patLen > 0) {
            const int rot = ((rotation % patLen) + patLen) % patLen;
            for (int i = 0; i < patLen; ++i) {
                mEuclideanPattern[i] = basePat[(i + rot) % patLen];
            }
        }
    }

    bool IsGateOpen(int step) const {
        if (!mEuclideanEnabled || mEuclideanPatternLen <= 0) {
            return true;
        }
        const int idx = ((step % mEuclideanPatternLen) + mEuclideanPatternLen) % mEuclideanPatternLen;
        return mEuclideanPattern[idx] == 1;
    }

    // Signed offset to add to the interval that follows the CURRENT step.
    // Even steps get a longer interval (so the off-beat lands late),
    // odd steps get a shorter one (so each pair of steps still sums to 2 * stepDuration).
    double GetStepOffsetSeconds(double stepDurationSec) const {
        const double s = std::clamp(mSwing, 0.0, 0.75);
        return ((mStepIndex % 2) == 0 ? 1.0 : -1.0) * stepDurationSec * s;
    }

    int BuildExpandedPool(std::array<int, kMaxPoolSize>& outPool) const {
        const int* source = mLatch ? mLatchedNotes.data() : mHeldNotes.data();
        const int sourceCount = mLatch ? mLatchedCount : mHeldCount;
        if (sourceCount <= 0) {
            return 0;
        }

        std::array<int, kMaxNotes> base{};
        for (int i = 0; i < sourceCount; ++i) {
            base[i] = source[i];
        }

        if (mMode != Mode::Order) {
            std::sort(base.begin(), base.begin() + sourceCount);
        }

        int poolSize = 0;
        for (int oct = 0; oct < mOctaves; ++oct) {
            const int transpose = 12 * oct;
            for (int i = 0; i < sourceCount; ++i) {
                const int n = base[i] + transpose;
                // Skip notes beyond the MIDI range instead of leaving silent gaps
                if (n <= 127 && poolSize < kMaxPoolSize) {
                    outPool[poolSize++] = n;
                }
            }
        }
        return poolSize;
    }

    StepResult NextStep(double stepDurationSec = 0.125) {
        std::array<int, kMaxPoolSize> pool; // only [0, poolLen) is ever read
        const int poolLen = BuildExpandedPool(pool);
        if (poolLen <= 0) {
            ResetIndices();
            StepResult empty;
            empty.poolEmpty = true;
            return empty;
        }

        StepResult result;
        result.swingDelaySec = GetStepOffsetSeconds(stepDurationSec);
        const bool gateOpen = IsGateOpen(mStepIndex);
        ++mStepIndex;

        if (!gateOpen) {
            return result; // a rest: no note, but timing (incl. swing) still applies
        }

        int chosenNote = -1;

        switch (mMode) {
        case Mode::Up:
        case Mode::Order: {
            chosenNote = pool[mNoteIndex % poolLen];
            ++mNoteIndex;
            break;
        }
        case Mode::Down: {
            const int revIdx = (poolLen - 1) - (mNoteIndex % poolLen);
            chosenNote = pool[revIdx];
            ++mNoteIndex;
            break;
        }
        case Mode::UpDown: {
            if (poolLen == 1) {
                chosenNote = pool[0];
            }
            else {
                // pool + pool[-2:0:-1] -> length = 2 * poolLen - 2
                const int bounceLen = (2 * poolLen) - 2;
                const int pos = mNoteIndex % bounceLen;
                const int idx = (pos < poolLen) ? pos : (bounceLen - pos);
                chosenNote = pool[idx];
            }
            ++mNoteIndex;
            break;
        }
        case Mode::PedalLow: {
            if ((mNoteIndex % 2) == 0 || poolLen == 1) {
                chosenNote = pool[0];
            }
            else {
                const int upperLen = poolLen - 1;
                const int upperIdx = ((mNoteIndex - 1) / 2) % upperLen;
                chosenNote = pool[1 + upperIdx];
            }
            ++mNoteIndex;
            break;
        }
        case Mode::Random: {
            const int idx = static_cast<int>(NextRandUint32() % static_cast<uint32_t>(poolLen));
            chosenNote = pool[idx];
            ++mNoteIndex;
            break;
        }
        case Mode::Markov: {
            const int idx = NextMarkovIndex(poolLen);
            chosenNote = pool[idx];
            ++mNoteIndex;
            break;
        }
        default: {
            chosenNote = pool[mNoteIndex % poolLen];
            ++mNoteIndex;
            break;
        }
        }

        result.note = chosenNote;
        result.hasNote = (chosenNote >= 0);
        return result;
    }

private:
    void AddActiveKey(int note) {
        if (!mActiveKeys[note]) {
            mActiveKeys[note] = true;
            ++mActiveKeyCount;
        }
    }

    void RemoveActiveKey(int note) {
        if (mActiveKeys[note]) {
            mActiveKeys[note] = false;
            if (mActiveKeyCount > 0) {
                --mActiveKeyCount;
            }
        }
    }

    static void AddUniqueToList(std::array<int, kMaxNotes>& list, int& count, int note) {
        for (int i = 0; i < count; ++i) {
            if (list[i] == note) {
                return;
            }
        }
        if (count < kMaxNotes) {
            list[count++] = note;
        }
    }

    static void RemoveFromList(std::array<int, kMaxNotes>& list, int& count, int note) {
        int writePos = 0;
        for (int i = 0; i < count; ++i) {
            if (list[i] != note) {
                list[writePos++] = list[i];
            }
        }
        count = writePos;
    }

    // Fast real-time-safe xorshift32 PRNG (no heap allocations or locks)
    uint32_t NextRandUint32() {
        uint32_t x = mRngState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        mRngState = (x == 0) ? 0x9E3779B9u : x;
        return mRngState;
    }

    double NextRand01() {
        constexpr double kInvMax = 1.0 / 4294967296.0;
        return static_cast<double>(NextRandUint32()) * kInvMax;
    }

    int NextMarkovIndex(int poolLen) {
        if (poolLen <= 1) {
            mMarkovIdx = 0;
            return 0;
        }

        const int curr = ((mMarkovIdx % poolLen) + poolLen) % poolLen;

        struct Candidate {
            int idx;
            double weight;
        };

        std::array<Candidate, 5> cands{};
        int numCands = 0;
        double totalWeight = 0.0;

        auto addCand = [&](int idx, double w) {
            const int wrapped = ((idx % poolLen) + poolLen) % poolLen;
            cands[numCands++] = { wrapped, w };
            totalWeight += w;
        };

        // 1. Repeat same note
        addCand(curr, 0.15);
        // 2. Neighbor steps (-1 / +1)
        addCand(curr - 1, 0.30);
        addCand(curr + 1, 0.30);
        // 3. Wider jump: +/- 12 if poolLen > 12, else +/- 2
        const int jump = (poolLen > 12) ? 12 : 2;
        addCand(curr + jump, 0.125);
        addCand(curr - jump, 0.125);

        const double pick = NextRand01() * totalWeight;
        double accum = 0.0;
        int chosen = cands[0].idx;

        for (int i = 0; i < numCands; ++i) {
            accum += cands[i].weight;
            if (pick <= accum) {
                chosen = cands[i].idx;
                break;
            }
        }

        mMarkovIdx = chosen;
        return mMarkovIdx;
    }

    // Maximally even pattern: step i is a pulse when (i * pulses) % steps < pulses.
    // Always starts on a pulse (when pulses > 0); use the rotation parameter to shift it.
    // E(5,8) -> 1 0 1 0 1 1 0 1  (cyclic gaps 2,2,1,2,1)
    static int GenerateEuclideanPattern(int pulses, int steps,
        std::array<uint8_t, kMaxEuclideanSteps>& outPattern) {
        if (steps <= 0) {
            return 0;
        }
        const int clampedSteps = std::min(steps, kMaxEuclideanSteps);
        const int clampedPulses = std::clamp(pulses, 0, clampedSteps);

        for (int i = 0; i < clampedSteps; ++i) {
            outPattern[i] = (((i * clampedPulses) % clampedSteps) < clampedPulses) ? 1 : 0;
        }
        return clampedSteps;
    }

    std::array<int, kMaxNotes> mHeldNotes{};
    int mHeldCount = 0;

    std::array<int, kMaxNotes> mLatchedNotes{};
    int mLatchedCount = 0;

    std::array<bool, kMaxNotes> mActiveKeys{};
    int mActiveKeyCount = 0;

    int mOctaves = 2;
    Mode mMode = Mode::UpDown;
    int mStepIndex = 0;
    int mNoteIndex = 0;
    int mMarkovIdx = 0;

    bool mLatch = false;
    double mSwing = 0.0;

    bool mEuclideanEnabled = false;
    int mEuclideanSteps = 8;
    int mEuclideanPulses = 5;
    int mEuclideanRotation = 0;
    int mEuclideanPatternLen = 0;
    std::array<uint8_t, kMaxEuclideanSteps> mEuclideanPattern{};

    uint32_t mRngState = 0x12345678u;
};
