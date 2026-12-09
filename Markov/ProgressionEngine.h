#pragma once

#include "ChordEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// Progression proposals: database + matcher + "sequence" rule + functional generator.
// No iPlug dependencies, no heap allocation. Works on scale degrees (0 = I ... 6 = vii).
namespace prog {

constexpr int kMaxProgChords = 8;

struct ProgChord {
    int8_t degree;    // 0..6 for a diatonic chord, -1 for a chromatic (borrowed) chord
    int8_t rootSemis; // chromatic only: root in semitones above the tonic
    int8_t quality;   // chromatic only: ChordEngine::Quality as int
};

constexpr ProgChord D(int degree) { return { static_cast<int8_t>(degree), 0, 0 }; }
constexpr ProgChord X(int rootSemis, int quality) {
    return { static_cast<int8_t>(-1), static_cast<int8_t>(rootSemis), static_cast<int8_t>(quality) };
}

constexpr int kQMaj = 0; // ChordEngine::Quality::Maj

// Mood / genre tags. The Mood parameter picks one (0 = Any, n = bit n-1).
constexpr uint32_t kPop = 1u << 0;
constexpr uint32_t kFolk = 1u << 1;
constexpr uint32_t kRock = 1u << 2;
constexpr uint32_t kJazz = 1u << 3;
constexpr uint32_t kBallad = 1u << 4;
constexpr uint32_t kCine = 1u << 5;
constexpr uint32_t kDrama = 1u << 6;
constexpr uint32_t kMelan = 1u << 7;
constexpr uint32_t kUplift = 1u << 8;

// Scale masks (bit = ChordEngine::ScaleType). 0 means "any scale".
constexpr uint32_t kMajorish = (1u << 0) | (1u << 3) | (1u << 4);                          // Ionian, Lydian, Mixolydian
constexpr uint32_t kMinorish = (1u << 1) | (1u << 2) | (1u << 5) | (1u << 7) | (1u << 8); // Dorian, Phrygian, Aeolian, Harm/Mel minor

struct ProgRow {
    const char* name;
    int len;
    ProgChord chords[kMaxProgChords];
    bool loop;          // loops are matched at any rotation; others only from their first chord
    int weight;         // 1..10, how common / useful
    uint32_t tags;
    uint32_t scaleMask; // 0 = any
};

// Written in degrees of a major-style scale; chords are instantiated on the active scale.
inline constexpr ProgRow kRows[] = {
    { "I-vi-IV-ii",       4, { D(0), D(5), D(3), D(1) }, true,  5, kFolk | kMelan, 0 },
    { "I-vi-IV-V",        4, { D(0), D(5), D(3), D(4) }, true,  8, kPop | kBallad | kUplift, 0 },
    { "I-vi-ii-V",        4, { D(0), D(5), D(1), D(4) }, true,  6, kJazz | kPop, 0 },
    { "I-vi-iii-IV",      4, { D(0), D(5), D(2), D(3) }, true,  4, kCine | kMelan, 0 },
    { "I-vi-bVI-V",       4, { D(0), D(5), X(8, kQMaj), D(4) }, true, 4, kDrama | kRock | kCine, kMajorish },
    { "vi-V-IV-V",        4, { D(5), D(4), D(3), D(4) }, false, 3, kMelan | kPop, 0 },
    { "vi-V-IV-I",        4, { D(5), D(4), D(3), D(0) }, false, 4, kMelan | kPop | kBallad, 0 },
    { "vi-V-I-IV",        4, { D(5), D(4), D(0), D(3) }, true,  4, kPop | kUplift, 0 },
    { "vi-V-I",           3, { D(5), D(4), D(0) },       false, 3, kPop | kFolk, 0 },
    { "vi-V-IV-iii",      4, { D(5), D(4), D(3), D(2) }, false, 3, kMelan | kCine | kBallad, 0 },
    { "vi-V-vi-IV",       4, { D(5), D(4), D(5), D(3) }, true,  3, kMelan | kFolk, 0 },
    { "I-V-vi-IV",        4, { D(0), D(4), D(5), D(3) }, true, 10, kPop | kUplift | kRock, 0 },
    { "I-IV-V-I",         4, { D(0), D(3), D(4), D(0) }, false, 6, kRock | kFolk, 0 },
    { "I-IV-V-IV",        4, { D(0), D(3), D(4), D(3) }, true,  3, kRock, 0 },
    { "I-IV-I-V",         4, { D(0), D(3), D(0), D(4) }, true,  3, kFolk | kRock, 0 },
    { "ii-V-I",           3, { D(1), D(4), D(0) },       false, 6, kJazz, 0 },
    { "vi-ii-V-I",        4, { D(5), D(1), D(4), D(0) }, false, 5, kJazz, 0 },
    { "iii-vi-ii-V-I",    5, { D(2), D(5), D(1), D(4), D(0) }, false, 4, kJazz, 0 },
    { "ii-V-I-vi",        4, { D(1), D(4), D(0), D(5) }, true,  3, kJazz | kPop, 0 },
    { "I-bVII-IV-I",      4, { D(0), X(10, kQMaj), D(3), D(0) }, false, 4, kRock, kMajorish },
    { "I-bVII-bVI-bVII",  4, { D(0), X(10, kQMaj), X(8, kQMaj), X(10, kQMaj) }, true, 3, kRock | kCine | kDrama, kMajorish },
    { "I-bIII-IV-V",      4, { D(0), X(3, kQMaj), D(3), D(4) }, false, 2, kRock, kMajorish },
    { "I-iii-IV-V",       4, { D(0), D(2), D(3), D(4) }, false, 3, kPop | kBallad, 0 },
    { "I-IV-vi-V",        4, { D(0), D(3), D(5), D(4) }, true,  4, kPop | kUplift, 0 },
    { "Canon",            8, { D(0), D(4), D(5), D(2), D(3), D(0), D(3), D(4) }, true, 6, kBallad | kCine | kPop, 0 },
    { "IV-V-iii-vi",      4, { D(3), D(4), D(2), D(5) }, true,  6, kPop | kUplift | kMelan, 0 },
    // Minor-oriented (degrees of Aeolian / Dorian / ...)
    { "i-VI-III-VII",     4, { D(0), D(5), D(2), D(6) }, true,  8, kPop | kDrama | kRock, kMinorish },
    { "i-VII-VI-V",       4, { D(0), D(6), D(5), D(4) }, true,  5, kDrama | kCine, kMinorish },
    { "i-iv-VII-III",     4, { D(0), D(3), D(6), D(2) }, true,  5, kMelan | kRock, kMinorish },
    { "i-VI-VII",         3, { D(0), D(5), D(6) },       true,  4, kDrama | kCine | kRock, kMinorish },
    { "i-iv-v-i",         4, { D(0), D(3), D(4), D(0) }, false, 3, kFolk | kMelan, kMinorish },
    { "i-VII-VI-VII",     4, { D(0), D(6), D(5), D(6) }, true,  3, kCine | kDrama, kMinorish },
};

constexpr int kNumRows = static_cast<int>(sizeof(kRows) / sizeof(kRows[0]));

struct Proposal {
    std::array<ProgChord, kMaxProgChords> chords{};
    int length = 0;
    int source = 0; // 0 = database, 1 = sequence rule, 2 = generator
    const char* name = "";
    uint32_t hash = 0;
};

class Engine {
public:
    struct Context {
        int scale = 0;            // ChordEngine::ScaleType as int
        int tag = 0;              // 0 = any
        double temperature = 1.0; // low = predictable, high = adventurous
        int genLength = 4;        // length for sequence/generated proposals
    };

    // Call whenever the played phrase changes: reseeds the random generator (so the same seed and
    // phrase give the same proposals in the same order) and forgets recent proposals.
    void Reseed(uint32_t seed, const int* phrase, int n) {
        uint32_t h = seed * 2654435761u + 0x9E3779B9u;
        for (int i = 0; i < n; ++i) {
            h = (h ^ static_cast<uint32_t>(phrase[i] + 1)) * 16777619u;
        }
        mRng = (h != 0) ? h : 0x12345678u;
        mTabuCount = 0;
        mTabuPos = 0;
    }

    // phrase: 2..3 scale degrees (0..6). Returns false only when the phrase is unusable.
    bool Propose(const int* phrase, int n, const Context& ctx, Proposal& out) {
        if (n < 2 || n > 3) {
            return false;
        }
        const double temperature = std::clamp(ctx.temperature, 0.2, 3.0);
        const int genLen = std::clamp(std::max(ctx.genLength, n + 1), 2, kMaxProgChords);
        int nc = 0;

        // 1. Database matches (exact, adjacent); loops match at any rotation
        for (int r = 0; r < kNumRows && nc < kMaxCands - 2; ++r) {
            const ProgRow& row = kRows[r];
            if (row.scaleMask != 0 && ((row.scaleMask >> ctx.scale) & 1u) == 0) {
                continue;
            }
            if (ctx.tag > 0 && ((row.tags >> (ctx.tag - 1)) & 1u) == 0) {
                continue;
            }
            if (row.len <= n) {
                continue; // nothing left to propose
            }
            const int starts = row.loop ? row.len : 1;
            for (int s = 0; s < starts && nc < kMaxCands - 2; ++s) {
                bool ok = true;
                for (int i = 0; i < n; ++i) {
                    if (row.chords[(s + i) % row.len].degree != phrase[i]) {
                        ok = false;
                        break;
                    }
                }
                if (!ok) {
                    continue;
                }
                Cand& c = mCands[nc++];
                c.p = Proposal{};
                c.p.length = row.len;
                c.p.source = 0;
                c.p.name = row.name;
                for (int j = 0; j < row.len; ++j) {
                    c.p.chords[j] = row.chords[(s + j) % row.len];
                }
                c.p.hash = HashProposal(c.p);
                c.w = row.weight * ((n >= 3) ? 1.5 : 1.0);
            }
        }

        // 2. Sequence rule: a constant step in scale degrees (C A -> C Am F Dm)
        {
            const int step = Wrap3(phrase[1] - phrase[0]);
            bool ok = (step != 0);
            for (int i = 2; i < n && ok; ++i) {
                ok = (Wrap3(phrase[i] - phrase[i - 1]) == step);
            }
            if (ok) {
                Cand& c = mCands[nc++];
                c.p = Proposal{};
                c.p.length = genLen;
                c.p.source = 1;
                c.p.name = "Sequence";
                for (int j = 0; j < genLen; ++j) {
                    c.p.chords[j] = D((((phrase[0] + j * step) % 7) + 7) % 7);
                }
                c.p.hash = HashProposal(c.p);
                c.w = 3.0;
            }
        }

        // 3. Always one generated candidate; its weight grows with the temperature
        {
            Cand& c = mCands[nc++];
            Generate(phrase, n, genLen, temperature, c.p);
            c.w = 2.0 * temperature;
        }

        // Pick among candidates not proposed recently, weighted and shaped by the temperature
        std::array<double, kMaxCands> weights{};
        double total = 0.0;
        for (int i = 0; i < nc; ++i) {
            weights[i] = IsTabu(mCands[i].p.hash) ? 0.0 : std::pow(mCands[i].w, 1.0 / temperature);
            total += weights[i];
        }

        if (total <= 0.0) {
            // Everything has been seen: try fresh generated progressions, else start over
            for (int attempt = 0; attempt < 8; ++attempt) {
                Proposal g;
                Generate(phrase, n, genLen, temperature, g);
                if (!IsTabu(g.hash)) {
                    out = g;
                    PushTabu(g.hash);
                    return true;
                }
            }
            mTabuCount = 0;
            mTabuPos = 0;
            out = mCands[nc - 1].p;
            PushTabu(out.hash);
            return true;
        }

        const int pick = PickWeighted(weights.data(), nc, total);
        out = mCands[pick].p;
        PushTabu(out.hash);
        return true;
    }

private:
    struct Cand {
        Proposal p;
        double w = 0.0;
    };

    static constexpr int kMaxCands = 96;
    static constexpr int kTabuSize = 8;

    // First-order transition weights between degrees (rows sum to 100): from I, ii, iii, IV, V, vi, vii
    static constexpr int kMatrix[7][7] = {
        { 5, 15, 10, 30, 20, 20, 0 },
        { 5, 5, 10, 10, 55, 5, 10 },
        { 5, 15, 0, 30, 10, 40, 0 },
        { 25, 15, 5, 5, 40, 10, 0 },
        { 55, 5, 5, 10, 5, 20, 0 },
        { 10, 25, 10, 35, 20, 0, 0 },
        { 60, 0, 20, 0, 10, 10, 0 },
    };

    // Difference between two degrees folded into -3..+3 (shortest way around the scale)
    static int Wrap3(int d) {
        d = ((d % 7) + 7) % 7;
        return (d > 3) ? d - 7 : d;
    }

    static uint32_t HashProposal(const Proposal& p) {
        uint32_t h = 2166136261u;
        auto mix = [&](uint32_t v) { h ^= v; h *= 16777619u; };
        mix(static_cast<uint32_t>(p.length));
        for (int i = 0; i < p.length; ++i) {
            mix(static_cast<uint32_t>(p.chords[i].degree + 1));
            mix(static_cast<uint32_t>(p.chords[i].rootSemis + 16));
            mix(static_cast<uint32_t>(p.chords[i].quality + 1));
        }
        return h;
    }

    uint32_t NextU32() {
        uint32_t x = mRng;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        mRng = (x == 0) ? 0x9E3779B9u : x;
        return mRng;
    }

    double NextRand01() { return static_cast<double>(NextU32()) * (1.0 / 4294967296.0); }

    int PickWeighted(const double* w, int n, double total) {
        if (total <= 0.0) {
            return static_cast<int>(NextU32() % static_cast<uint32_t>(n));
        }
        const double pick = NextRand01() * total;
        double acc = 0.0;
        int last = 0;
        for (int i = 0; i < n; ++i) {
            if (w[i] > 0.0) {
                last = i;
            }
            acc += w[i];
            if (pick <= acc && w[i] > 0.0) {
                return i;
            }
        }
        return last;
    }

    bool IsTabu(uint32_t hash) const {
        for (int i = 0; i < mTabuCount; ++i) {
            if (mTabu[i] == hash) {
                return true;
            }
        }
        return false;
    }

    void PushTabu(uint32_t hash) {
        mTabu[mTabuPos] = hash;
        mTabuPos = (mTabuPos + 1) % kTabuSize;
        mTabuCount = std::min(mTabuCount + 1, kTabuSize);
    }

    // Continue the phrase with weighted random steps; the last chord is biased to lead back to the first
    void Generate(const int* phrase, int n, int len, double temperature, Proposal& p) {
        p = Proposal{};
        p.length = len;
        p.source = 2;
        p.name = "Generated";
        for (int i = 0; i < n; ++i) {
            p.chords[i] = D(phrase[i]);
        }
        const int first = phrase[0];
        for (int k = n; k < len; ++k) {
            const int cur = p.chords[k - 1].degree;
            std::array<double, 7> w{};
            double total = 0.0;
            for (int t = 0; t < 7; ++t) {
                double x = kMatrix[cur][t];
                if (k == len - 1) {
                    x *= std::max(0.2, kMatrix[t][first] / 20.0);
                }
                x = (x > 0.0) ? std::pow(x, 1.0 / temperature) : 0.0;
                w[t] = x;
                total += x;
            }
            p.chords[k] = D(PickWeighted(w.data(), 7, total));
        }
        p.hash = HashProposal(p);
    }

    std::array<Cand, kMaxCands> mCands{};
    std::array<uint32_t, kTabuSize> mTabu{};
    int mTabuCount = 0;
    int mTabuPos = 0;
    uint32_t mRng = 0x12345678u;
};

} // namespace prog
