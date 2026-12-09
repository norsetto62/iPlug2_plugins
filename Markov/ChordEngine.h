#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

// Pure chord-building logic: no iPlug dependencies, no heap allocation.
// Turns one input MIDI note into a small set of output notes.
class ChordEngine {
public:
    enum class Source : int { Fixed = 0, Scale, NumSources };
    enum class Complexity : int { Triad = 0, Seventh, Sus2, Sus4, NumComplexities };
    enum class OffScale : int { SnapDown = 0, Ignore, SingleNote, NumPolicies };
    enum class Spread : int { Close = 0, Drop2, Open, NumSpreads };
    enum class Quality : int { Maj = 0, Min, Dim, Aug, Sus2, Sus4, Dom7, Maj7, Min7, NumQualities };
    enum class ScaleType : int {
        Ionian = 0, Dorian, Phrygian, Lydian, Mixolydian, Aeolian, Locrian,
        HarmonicMinor, MelodicMinor, NumScales
    };

    static constexpr int kMaxChordNotes = 5; // 4-note chord + bass

    struct Chord {
        std::array<int, kMaxChordNotes> notes{};
        int count = 0;
    };

    void SetSource(Source s) { mSource = s; }
    void SetKey(int pitchClass) { mKey = ((pitchClass % 12) + 12) % 12; }
    void SetScale(ScaleType s) { mScale = s; }
    void SetComplexity(Complexity c) { mComplexity = c; }
    void SetQuality(Quality q) { mQuality = q; }
    void SetOffScale(OffScale o) { mOffScale = o; }
    void SetInversion(int inversion) { mInversion = std::clamp(inversion, 0, 3); }
    void SetSpread(Spread s) { mSpread = s; }
    void SetBass(bool enabled) { mBass = enabled; }
    void SetVoiceLeading(bool enabled) { mVoiceLeading = enabled; }

    int GetKey() const { return mKey; }

    // Scale degree (0..6) of a MIDI note by pitch class, or -1 if it is outside the scale.
    // This is the single place that decides how keys map to degrees, so an alternative
    // mapping (e.g. white keys only) can later replace it without touching anything else.
    int DegreeForNote(int midiNote) const {
        const int rel = RelativePitchClass(midiNote);
        const auto& sc = kScaleTable[static_cast<int>(mScale)];
        for (int i = 0; i < 7; ++i) {
            if (sc[i] == rel) {
                return i;
            }
        }
        return -1;
    }

    // Returns false when the note should produce nothing (OffScale::Ignore).
    // leadState (optional) holds the previous chord's closed voicing. It is read when voice leading is
    // on and updated on every call, so the caller owns it and can clear it (count = 0) to start fresh.
    bool Build(int inputNote, Chord& out, Chord* leadState = nullptr) const {
        return BuildWithSource(mSource, inputNote, out, leadState);
    }

    // Diatonic chord on a scale degree (0..6), whatever the Source setting is.
    // tonicNote is the MIDI note of the tonic that anchors the register.
    bool BuildDegree(int degree, int tonicNote, Chord& out, Chord* leadState = nullptr) const {
        out.count = 0;
        if (degree < 0 || degree > 6) {
            return false;
        }
        const int root = tonicNote + kScaleTable[static_cast<int>(mScale)][degree];
        return BuildWithSource(Source::Scale, root, out, leadState);
    }

    // Borrowed chord: fixed quality on a root given in semitones above the tonic (e.g. bVI = 8, Maj)
    bool BuildChromatic(int rootSemis, int quality, int tonicNote, Chord& out, Chord* leadState = nullptr) const {
        out.count = 0;
        const int root = tonicNote + rootSemis;
        if (root < 0 || root > 127) {
            return false;
        }
        const IntervalSet& set = kQualityTable[std::clamp(quality, 0, kNumQualitiesInt - 1)];
        for (int i = 0; i < set.count; ++i) {
            Push(out, root + set.iv[i]);
        }
        if (out.count == 0) {
            return false;
        }
        ApplyVoicing(out, leadState);
        return out.count > 0;
    }

    // Degree of a played note for building a phrase: in-scale notes map directly, off-scale notes
    // snap down when the policy is SnapDown, otherwise -1 (the note is not part of the phrase).
    int PhraseDegree(int midiNote) const {
        const int direct = DegreeForNote(midiNote);
        if (direct >= 0) {
            return direct;
        }
        if (mOffScale != OffScale::SnapDown) {
            return -1;
        }
        const auto& sc = kScaleTable[static_cast<int>(mScale)];
        const int rel = RelativePitchClass(midiNote);
        int degree = 0;
        for (int i = 0; i < 7; ++i) {
            if (sc[i] <= rel) {
                degree = i;
            }
        }
        return degree;
    }

    // Semitones above the tonic of a scale degree in the current scale
    int DegreeSemitones(int degree) const {
        return kScaleTable[static_cast<int>(mScale)][std::clamp(degree, 0, 6)];
    }

    bool BuildWithSource(Source source, int inputNote, Chord& out, Chord* leadState) const {
        out.count = 0;
        if (inputNote < 0 || inputNote > 127) {
            return false;
        }
        bool applyVoicing = true;
        if (source == Source::Fixed) {
            BuildFixed(inputNote, out);
        }
        else {
            if (!BuildFromScale(inputNote, out, applyVoicing)) {
                return false;
            }
        }
        if (out.count == 0) {
            return false;
        }
        if (applyVoicing) {
            ApplyVoicing(out, leadState);
        }
        return out.count > 0;
    }

private:
    struct IntervalSet {
        int count;
        int iv[kMaxChordNotes];
    };

    static constexpr int kNumScalesInt = static_cast<int>(ScaleType::NumScales);
    static constexpr int kScaleTable[kNumScalesInt][7] = {
        { 0, 2, 4, 5, 7, 9, 11 }, // Ionian
        { 0, 2, 3, 5, 7, 9, 10 }, // Dorian
        { 0, 1, 3, 5, 7, 8, 10 }, // Phrygian
        { 0, 2, 4, 6, 7, 9, 11 }, // Lydian
        { 0, 2, 4, 5, 7, 9, 10 }, // Mixolydian
        { 0, 2, 3, 5, 7, 8, 10 }, // Aeolian
        { 0, 1, 3, 5, 6, 8, 10 }, // Locrian
        { 0, 2, 3, 5, 7, 8, 11 }, // Harmonic minor
        { 0, 2, 3, 5, 7, 9, 11 }, // Melodic minor (ascending)
    };

    static constexpr int kNumQualitiesInt = static_cast<int>(Quality::NumQualities);
    static constexpr IntervalSet kQualityTable[kNumQualitiesInt] = {
        { 3, { 0, 4, 7, 0 } },  // maj
        { 3, { 0, 3, 7, 0 } },  // min
        { 3, { 0, 3, 6, 0 } },  // dim
        { 3, { 0, 4, 8, 0 } },  // aug
        { 3, { 0, 2, 7, 0 } },  // sus2
        { 3, { 0, 5, 7, 0 } },  // sus4
        { 4, { 0, 4, 7, 10 } }, // 7
        { 4, { 0, 4, 7, 11 } }, // maj7
        { 4, { 0, 3, 7, 10 } }, // m7
    };

    static void Push(Chord& c, int note) {
        // Notes outside the MIDI range are dropped rather than wrapped
        if (note >= 0 && note <= 127 && c.count < kMaxChordNotes) {
            c.notes[c.count++] = note;
        }
    }

    int RelativePitchClass(int midiNote) const {
        return (((midiNote - mKey) % 12) + 12) % 12;
    }

    void BuildFixed(int root, Chord& out) const {
        const IntervalSet& set = kQualityTable[static_cast<int>(mQuality)];
        for (int i = 0; i < set.count; ++i) {
            Push(out, root + set.iv[i]);
        }
    }

    bool BuildFromScale(int inputNote, Chord& out, bool& applyVoicing) const {
        const auto& sc = kScaleTable[static_cast<int>(mScale)];
        const int rel = RelativePitchClass(inputNote);

        int degree = DegreeForNote(inputNote);
        int root = inputNote;

        if (degree < 0) {
            switch (mOffScale) {
            case OffScale::Ignore:
                return false;
            case OffScale::SingleNote:
                Push(out, inputNote);
                applyVoicing = false; // "play as is": no inversion, spread or bass
                return out.count > 0;
            case OffScale::SnapDown:
            default:
                // Scale tables ascend and start at 0, so a lower-or-equal degree always exists
                degree = 0;
                for (int i = 0; i < 7; ++i) {
                    if (sc[i] <= rel) {
                        degree = i;
                    }
                }
                root = inputNote - (rel - sc[degree]);
                break;
            }
        }

        // Absolute semitone offset of scale step i, continuing into the next octave past 6
        auto step = [&](int i) { return sc[i % 7] + 12 * (i / 7); };
        const int base = step(degree);
        const int fifth = step(degree + 4) - base;

        switch (mComplexity) {
        case Complexity::Seventh:
            Push(out, root);
            Push(out, root + step(degree + 2) - base);
            Push(out, root + fifth);
            Push(out, root + step(degree + 6) - base);
            break;
        case Complexity::Sus2:
            Push(out, root);
            Push(out, root + 2);
            Push(out, root + fifth);
            break;
        case Complexity::Sus4:
            Push(out, root);
            Push(out, root + 5);
            Push(out, root + fifth);
            break;
        case Complexity::Triad:
        default:
            Push(out, root);
            Push(out, root + step(degree + 2) - base);
            Push(out, root + fifth);
            break;
        }
        return out.count > 0;
    }

    // Inversion, then spread, then optional bass. Works on a copy and re-filters to 0..127 at the end,
    // so notes pushed up an octave can't be lost to the range check made while the chord was built.
    // Voice leading: try every inversion at three octave placements (-12, 0, +12 around the played key)
    // and keep the one that moves least from the previous chord. Cost = how far each new note is from
    // its nearest old note, plus how far each old note is from its nearest new note, so changing
    // between triads and sevenths is handled too. A tiny tie-break prefers a similar average pitch.
    static void ChooseLeadVoicing(std::array<int, kMaxChordNotes>& n, int count, const Chord& prev) {
        std::array<int, kMaxChordNotes> best = n;
        double bestCost = 1e18;

        for (int inv = 0; inv < count; ++inv) {
            for (int shift = -12; shift <= 12; shift += 12) {
                std::array<int, kMaxChordNotes> cand = n;
                bool inRange = true;
                for (int i = 0; i < count; ++i) {
                    if (i < inv) {
                        cand[i] += 12; // n is sorted, so these are the lowest notes
                    }
                    cand[i] += shift;
                    if (cand[i] < 0 || cand[i] > 127) {
                        inRange = false;
                    }
                }
                if (!inRange) {
                    continue;
                }

                double cost = 0.0;
                double avgCand = 0.0;
                double avgPrev = 0.0;
                for (int i = 0; i < count; ++i) {
                    int nearest = 1000;
                    for (int j = 0; j < prev.count; ++j) {
                        nearest = std::min(nearest, std::abs(cand[i] - prev.notes[j]));
                    }
                    cost += nearest;
                    avgCand += cand[i];
                }
                for (int j = 0; j < prev.count; ++j) {
                    int nearest = 1000;
                    for (int i = 0; i < count; ++i) {
                        nearest = std::min(nearest, std::abs(prev.notes[j] - cand[i]));
                    }
                    cost += nearest;
                    avgPrev += prev.notes[j];
                }
                avgCand /= count;
                avgPrev /= prev.count;
                cost += 0.01 * std::abs(avgCand - avgPrev);

                if (cost < bestCost) {
                    bestCost = cost;
                    best = cand;
                }
            }
        }
        n = best;
    }

    void ApplyVoicing(Chord& c, Chord* leadState) const {
        std::array<int, kMaxChordNotes> n = c.notes;
        int count = c.count;
        if (count <= 0) {
            return;
        }

        std::sort(n.begin(), n.begin() + count);
        const int root = n[0];

        if (mVoiceLeading && leadState != nullptr && leadState->count > 0) {
            // Follow the previous chord; the Inversion setting is not used here
            ChooseLeadVoicing(n, count, *leadState);
        }
        else {
            // Inversion: move the lowest notes up an octave (clamped to the chord size).
            // With voice leading on, this also sets the voicing of the first chord.
            const int inv = std::min(mInversion, count - 1);
            for (int i = 0; i < inv; ++i) {
                n[i] += 12;
            }
        }
        std::sort(n.begin(), n.begin() + count);

        // Remember the closed voicing (before spread and bass) as the reference for the next chord
        if (leadState != nullptr) {
            leadState->notes = n;
            leadState->count = count;
        }

        switch (mSpread) {
        case Spread::Drop2:
            // Second-highest note down an octave
            if (count >= 3) {
                n[count - 2] -= 12;
            }
            break;
        case Spread::Open:
            // Every second note up an octave: C E G -> C G E'
            for (int i = 1; i < count; i += 2) {
                n[i] += 12;
            }
            break;
        case Spread::Close:
        default:
            break;
        }

        if (mBass && count < kMaxChordNotes) {
            n[count++] = root - 12;
        }

        std::sort(n.begin(), n.begin() + count);

        c.count = 0;
        for (int i = 0; i < count; ++i) {
            const int v = n[i];
            if (v < 0 || v > 127) {
                continue;
            }
            if (c.count > 0 && c.notes[c.count - 1] == v) {
                continue; // drop duplicates (e.g. bass colliding with a dropped note)
            }
            c.notes[c.count++] = v;
        }
    }

    Source mSource = Source::Scale;
    int mKey = 0;
    ScaleType mScale = ScaleType::Ionian;
    Complexity mComplexity = Complexity::Triad;
    Quality mQuality = Quality::Maj;
    OffScale mOffScale = OffScale::SnapDown;
    int mInversion = 0;
    Spread mSpread = Spread::Close;
    bool mBass = false;
    bool mVoiceLeading = false;
};
