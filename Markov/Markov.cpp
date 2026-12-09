#include "Markov.h"
#include "IPlug_include_in_plug_src.h"
#include "IControls.h"
#include "IGraphics.h"

#include <algorithm>

using namespace iplug;
using namespace igraphics;

namespace
{
// Keys pressed this close together count as one chord gesture (only the first one enters the phrase)
constexpr double kChordWindowSec = 0.04;
// A longer gap between key presses starts a new phrase
constexpr double kPhraseTimeoutSec = 4.0;
}

Markov::Markov(const InstanceInfo& info)
  : Plugin(info, MakeConfig(kNumArpParams, 1))
{
  GetParam(kRateHz)->InitDouble("Rate", 8.0, 0.5, 32.0, 0.05, "Hz");
  GetParam(kGateRatio)->InitDouble("Gate", 0.75, 0.05, 0.98, 0.01, "ratio");

  // 7 modes matching Arpeggiator::Mode::Up .. Markov
  GetParam(kMode)->InitEnum("Mode", static_cast<int>(Arpeggiator::Mode::UpDown),
                            static_cast<int>(Arpeggiator::Mode::NumModes), // 7
                            "",                                            // label
                            0,                                             // flags
                            "",                                            // group
                            "Up", "Order", "Down", "UpDown", "PedalLow", "Random", "Markov");

  GetParam(kOctaves)->InitInt("Octaves", 2, 1, Arpeggiator::kMaxOctaves, "oct");
  GetParam(kLatch)->InitBool("Latch", false, "Latch");
  GetParam(kSwing)->InitDouble("Swing", 0.0, 0.0, 0.75, 0.01, "amt");

  GetParam(kEuclidEnabled)->InitBool("Euclid On", false, "Euclid");
  GetParam(kEuclidSteps)->InitInt("Euclid Steps", 8, 1, Arpeggiator::kMaxEuclideanSteps, "steps");
  GetParam(kEuclidPulses)->InitInt("Euclid Pulses", 5, 0, Arpeggiator::kMaxEuclideanSteps, "pulses");
  GetParam(kEuclidRotation)->InitInt("Euclid Rot", 0, -32, 32, "rot");

  // Defaults (As played + Arp) reproduce the plugin's behavior before chord mode existed
  GetParam(kInputMode)->InitEnum("Input", kInAsPlayed, 2, "", 0, "", "As played", "Chordify");
  GetParam(kOutputMode)->InitEnum("Output", kOutArp, 2, "", 0, "", "Block", "Arp");
  GetParam(kChordSource)->InitEnum("Source", static_cast<int>(ChordEngine::Source::Scale), 2, "", 0, "",
                                   "Fixed", "Scale");
  GetParam(kChordQuality)->InitEnum("Quality", static_cast<int>(ChordEngine::Quality::Maj),
                                    static_cast<int>(ChordEngine::Quality::NumQualities), "", 0, "",
                                    "maj", "min", "dim", "aug", "sus2", "sus4", "7", "maj7", "m7");
  GetParam(kChordKey)->InitEnum("Key", 0, 12, "", 0, "",
                                "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B");
  GetParam(kChordScale)->InitEnum("Scale", static_cast<int>(ChordEngine::ScaleType::Ionian),
                                  static_cast<int>(ChordEngine::ScaleType::NumScales), "", 0, "",
                                  "Ionian", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Aeolian",
                                  "Locrian", "Harm minor", "Mel minor");
  GetParam(kChordComplexity)->InitEnum("Complexity", static_cast<int>(ChordEngine::Complexity::Triad),
                                       static_cast<int>(ChordEngine::Complexity::NumComplexities), "", 0, "",
                                       "Triad", "7th", "Sus2", "Sus4");
  GetParam(kOffScale)->InitEnum("Off-scale", static_cast<int>(ChordEngine::OffScale::SnapDown),
                                static_cast<int>(ChordEngine::OffScale::NumPolicies), "", 0, "",
                                "Snap down", "Ignore", "Single note");
  GetParam(kLearnKey)->InitBool("Learn Key", false, "Learn");

  GetParam(kInversion)->InitEnum("Inversion", 0, 4, "", 0, "", "Root", "1st", "2nd", "3rd");
  GetParam(kSpread)->InitEnum("Spread", static_cast<int>(ChordEngine::Spread::Close),
                              static_cast<int>(ChordEngine::Spread::NumSpreads), "", 0, "",
                              "Close", "Drop 2", "Open");
  GetParam(kBassNote)->InitBool("Bass", false, "Bass");
  GetParam(kVoiceLeading)->InitBool("Voice Lead", false, "Lead");

  GetParam(kPropEnable)->InitBool("Propose", false, "Propose");
  GetParam(kMood)->InitEnum("Mood", 0, 10, "", 0, "",
                            "Any", "Pop", "Folk/Indie", "Rock", "Jazz/Soul", "Ballad",
                            "Cinematic", "Dramatic", "Melancholic", "Uplifting");
  GetParam(kCreativity)->InitDouble("Creativity", 1.0, 0.2, 2.0, 0.05, "");
  GetParam(kPropLength)->InitInt("Prop Length", 4, 3, 8, "chords");
  GetParam(kPropChordSec)->InitDouble("Chord Dur", 1.5, 0.4, 4.0, 0.1, "s");
  GetParam(kPropPause)->InitDouble("Pause", 1.0, 0.2, 3.0, 0.05, "s");
  GetParam(kSeed)->InitInt("Seed", 1, 0, 9999, "");
  GetParam(kReject)->InitBool("Reject", false, "Reject");

#if PLUG_HAS_UI
  mMakeGraphicsFunc = [&]() { return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS); };

  mLayoutFunc = [&](IGraphics* pGraphics) {
    pGraphics->AttachCornerResizer(EUIResizerMode::Scale, false);
    pGraphics->AttachPanelBackground(COLOR_DARK_GRAY);
    pGraphics->LoadFont("Roboto-Regular", ROBOTO_FN);

    // 7 rows x 5 columns. Needs PLUG_HEIGHT of roughly 700 (see config.h). Temporary layout.
    const IRECT area = pGraphics->GetBounds().GetPadded(-16.f);
    auto cell = [&](int row, int col, float pad) { return area.GetGridCell(row, col, 7, 5).GetPadded(pad); };

    // Row 0: timing
    pGraphics->AttachControl(new IVKnobControl(cell(0, 0, -8.f), kRateHz));
    pGraphics->AttachControl(new IVKnobControl(cell(0, 1, -8.f), kGateRatio));
    pGraphics->AttachControl(new IVMenuButtonControl(cell(0, 2, -12.f), kMode));
    pGraphics->AttachControl(new IVKnobControl(cell(0, 3, -8.f), kOctaves));
    pGraphics->AttachControl(new IVKnobControl(cell(0, 4, -8.f), kSwing));

    // Row 1: latch + euclid
    pGraphics->AttachControl(new IVSwitchControl(cell(1, 0, -12.f), kLatch));
    pGraphics->AttachControl(new IVSwitchControl(cell(1, 1, -12.f), kEuclidEnabled));
    pGraphics->AttachControl(new IVKnobControl(cell(1, 2, -8.f), kEuclidSteps));
    pGraphics->AttachControl(new IVKnobControl(cell(1, 3, -8.f), kEuclidPulses));
    pGraphics->AttachControl(new IVKnobControl(cell(1, 4, -8.f), kEuclidRotation));

    // Row 2: chord mode selection
    pGraphics->AttachControl(new IVMenuButtonControl(cell(2, 0, -12.f), kInputMode));
    pGraphics->AttachControl(new IVMenuButtonControl(cell(2, 1, -12.f), kOutputMode));
    pGraphics->AttachControl(new IVMenuButtonControl(cell(2, 2, -12.f), kChordSource));
    pGraphics->AttachControl(new IVMenuButtonControl(cell(2, 3, -12.f), kChordQuality));
    pGraphics->AttachControl(new IVMenuButtonControl(cell(2, 4, -12.f), kChordComplexity));

    // Row 3: key / scale
    pGraphics->AttachControl(new IVMenuButtonControl(cell(3, 0, -12.f), kChordKey));
    pGraphics->AttachControl(new IVMenuButtonControl(cell(3, 1, -12.f), kChordScale));
    pGraphics->AttachControl(new IVMenuButtonControl(cell(3, 2, -12.f), kOffScale));
    pGraphics->AttachControl(new IVSwitchControl(cell(3, 3, -12.f), kLearnKey));

    // Row 4: voicing
    pGraphics->AttachControl(new IVMenuButtonControl(cell(4, 0, -12.f), kInversion));
    pGraphics->AttachControl(new IVMenuButtonControl(cell(4, 1, -12.f), kSpread));
    pGraphics->AttachControl(new IVSwitchControl(cell(4, 2, -12.f), kBassNote));
    pGraphics->AttachControl(new IVSwitchControl(cell(4, 3, -12.f), kVoiceLeading));

    // Row 5: progression proposals
    pGraphics->AttachControl(new IVSwitchControl(cell(5, 0, -12.f), kPropEnable));
    pGraphics->AttachControl(new IVMenuButtonControl(cell(5, 1, -12.f), kMood));
    pGraphics->AttachControl(new IVKnobControl(cell(5, 2, -8.f), kCreativity));
    pGraphics->AttachControl(new IVKnobControl(cell(5, 3, -8.f), kPropLength));
    pGraphics->AttachControl(new IVKnobControl(cell(5, 4, -8.f), kPropChordSec));

    // Row 6
    pGraphics->AttachControl(new IVKnobControl(cell(6, 0, -8.f), kPropPause));
    pGraphics->AttachControl(new IVKnobControl(cell(6, 1, -8.f), kSeed));
    pGraphics->AttachControl(new IVSwitchControl(cell(6, 2, -12.f), kReject));
  };
#endif
}

void Markov::OnReset()
{
  // No MIDI and no shared-state surgery here: just request a flush. It runs at the top of the
  // next ProcessMidiMsg or ProcessBlock, whichever comes first, so it always happens before any
  // new note is emitted.
  mFlushPending = true;
  mLastReject = GetParam(kReject)->Bool(); // a restored switch position is not a reject request
}

void Markov::OnIdle()
{
  // UI thread: mirror a key learned on the audio thread into the parameters
  const int pc = mLearnedPc.exchange(-1);
  if (pc >= 0)
  {
    GetParam(kChordKey)->Set(pc);
    GetParam(kLearnKey)->Set(0.0);
    SendParameterValueFromDelegate(kChordKey, GetParam(kChordKey)->Value(), false);
    SendParameterValueFromDelegate(kLearnKey, 0.0, false);
  }
}

bool Markov::HasAnyActiveNotes() const { return mKeysDown > 0; }

void Markov::SendNoteOnRaw(int note, int velocity, int sampleOffset)
{
  IMidiMsg noteOn;
  noteOn.MakeNoteOnMsg(note, velocity, std::clamp(sampleOffset, 0, 65535), 0);
  SendMidiMsg(noteOn);
}

void Markov::SendNoteOffRaw(int note, int sampleOffset)
{
  IMidiMsg noteOff;
  // Signature is (noteNumber, offset, channel)
  noteOff.MakeNoteOffMsg(note, std::clamp(sampleOffset, 0, 65535), 0);
  SendMidiMsg(noteOff);
}

void Markov::SendNoteOffNow(int sampleOffset)
{
  if (mActiveNote >= 0 && mActiveNote <= 127)
  {
    SendNoteOffRaw(mActiveNote, sampleOffset);
  }
  mActiveNote = -1;
  mRemainingGateSamples = 0.0;
}

void Markov::SendAllNotesOff(int sampleOffset)
{
  // Signature is (idx, value, channel, offset). CC 123 expects data byte 0.
  IMidiMsg allOff;
  allOff.MakeControlChangeMsg(IMidiMsg::kAllNotesOff, 0.0, 0, std::clamp(sampleOffset, 0, 65535));
  SendMidiMsg(allOff);
}

void Markov::FlushIfPending()
{
  if (!mFlushPending)
  {
    return;
  }
  mFlushPending = false;

  // Explicit note-offs for whatever is actually sounding in the current output mode
  SendNoteOffNow(0);
  if (mOutputMode == kOutBlock)
  {
    for (int n = 0; n < 128; ++n)
    {
      if (mNoteRef[n] > 0)
      {
        SendNoteOffRaw(n, 0);
      }
    }
  }
  SendAllNotesOff(0); // safety net

  mNoteRef.fill(0);
  mKeyDown.fill(false);
  mKeysDown = 0;
  mLeadChord.count = 0;
  mPropState = kPropIdle;
  mPropChord.count = 0;
  mPhraseCount = 0;
  mLastNoteOnClock = -1;
  mArp.Clear();
  mSamplesUntilStep = 0.0;
  mRemainingGateSamples = 0.0;
}

void Markov::SyncChordParams()
{
  mChordify = GetParam(kInputMode)->Int() == kInChordify;

  mChord.SetSource(static_cast<ChordEngine::Source>(GetParam(kChordSource)->Int()));
  mChord.SetQuality(static_cast<ChordEngine::Quality>(GetParam(kChordQuality)->Int()));
  mChord.SetScale(static_cast<ChordEngine::ScaleType>(GetParam(kChordScale)->Int()));
  mChord.SetComplexity(static_cast<ChordEngine::Complexity>(GetParam(kChordComplexity)->Int()));
  mChord.SetOffScale(static_cast<ChordEngine::OffScale>(GetParam(kOffScale)->Int()));
  mChord.SetInversion(GetParam(kInversion)->Int());
  mChord.SetSpread(static_cast<ChordEngine::Spread>(GetParam(kSpread)->Int()));
  mChord.SetBass(GetParam(kBassNote)->Bool());
  mChord.SetVoiceLeading(GetParam(kVoiceLeading)->Bool());

  // The engine's key can be changed by Learn before the parameter catches up, so only
  // overwrite it when the parameter itself has changed (user or host automation).
  const int keyParam = GetParam(kChordKey)->Int();
  if (keyParam != mLastKeyParam)
  {
    mChord.SetKey(keyParam);
    mLastKeyParam = keyParam;
  }
}

void Markov::ApplyOutputMode(int newMode)
{
  if (newMode == mOutputMode)
  {
    return;
  }

  // Take down whatever the old mode was sounding
  if (mOutputMode == kOutArp)
  {
    SendNoteOffNow(0);
    mArp.Clear();
  }
  else
  {
    for (int n = 0; n < 128; ++n)
    {
      if (mNoteRef[n] > 0)
      {
        SendNoteOffRaw(n, 0);
      }
    }
  }

  mOutputMode = newMode;

  // Hand the currently held notes to the new mode
  if (mOutputMode == kOutArp)
  {
    for (int n = 0; n < 128; ++n)
    {
      if (mNoteRef[n] > 0)
      {
        mArp.NoteOn(n);
      }
    }
    mSamplesUntilStep = 0.0;
  }
  else
  {
    for (int n = 0; n < 128; ++n)
    {
      if (mNoteRef[n] > 0)
      {
        SendNoteOnRaw(n, mLastVelocity, 0);
      }
    }
  }
}

void Markov::AcquireNote(int note, int velocity, int sampleOffset)
{
  if (note < 0 || note > 127)
  {
    return;
  }
  if (mNoteRef[note]++ == 0)
  {
    if (mOutputMode == kOutBlock)
    {
      SendNoteOnRaw(note, velocity, sampleOffset);
    }
    else
    {
      mArp.NoteOn(note);
    }
  }
}

void Markov::ReleaseNote(int note, int sampleOffset)
{
  if (note < 0 || note > 127 || mNoteRef[note] == 0)
  {
    return;
  }
  if (--mNoteRef[note] == 0)
  {
    if (mOutputMode == kOutBlock)
    {
      SendNoteOffRaw(note, sampleOffset);
    }
    else
    {
      mArp.NoteOff(note);
    }
  }
}

void Markov::HandleKeyOn(int note, int velocity, int sampleOffset)
{
  if (note < 0 || note > 127)
  {
    return;
  }

  // Duplicate note-on for a key that is already down: release its previous chord first
  if (mKeyDown[note])
  {
    HandleKeyOff(note, sampleOffset);
  }

  // Learn key: the first note of a fresh phrase becomes the tonic
  const bool learnArmed = GetParam(kLearnKey)->Bool();
  if (!learnArmed)
  {
    mLearnLatched = false;
  }
  if (learnArmed && !mLearnLatched && mKeysDown == 0 && mChordify &&
      GetParam(kChordSource)->Int() == static_cast<int>(ChordEngine::Source::Scale))
  {
    const int pc = note % 12;
    mChord.SetKey(pc);
    mLearnedPc.store(pc);
    mLearnLatched = true; // don't relearn until the UI has cleared the Learn parameter
  }

  // Progression proposals: a new key ends any audition and feeds the phrase being collected
  if (mPropState != kPropIdle)
  {
    StopProposal(sampleOffset);
  }
  if (mChordify && GetParam(kPropEnable)->Bool())
  {
    CollectPhraseNote(note, sampleOffset);
  }

  // Fresh arp start: fire the first step at this note's position in the block
  if (mOutputMode == kOutArp && mArp.GetActiveKeyCount() == 0 && mActiveNote < 0)
  {
    mSamplesUntilStep = static_cast<double>(std::max(0, sampleOffset));
  }

  ChordEngine::Chord chord;
  if (mChordify)
  {
    if (!mChord.Build(note, chord, &mLeadChord))
    {
      return; // ignored (off-scale policy); its note-off will be a no-op
    }
  }
  else
  {
    chord.notes[0] = note;
    chord.count = 1;
  }

  mKeyChord[note] = chord;
  mKeyDown[note] = true;
  ++mKeysDown;
  mLastVelocity = std::clamp(velocity, 1, 127);

  for (int i = 0; i < chord.count; ++i)
  {
    AcquireNote(chord.notes[i], mLastVelocity, sampleOffset);
  }
}

void Markov::HandleKeyOff(int note, int sampleOffset)
{
  if (note < 0 || note > 127 || !mKeyDown[note])
  {
    return;
  }
  mKeyDown[note] = false;
  --mKeysDown;

  // Release exactly what this key generated, regardless of current settings
  const ChordEngine::Chord& chord = mKeyChord[note];
  for (int i = 0; i < chord.count; ++i)
  {
    ReleaseNote(chord.notes[i], sampleOffset);
  }
}

void Markov::CollectPhraseNote(int note, int sampleOffset)
{
  const double sr = GetSampleRate();
  const int64_t now = mClock + sampleOffset;

  if (mLastNoteOnClock >= 0)
  {
    const double gap = static_cast<double>(now - mLastNoteOnClock) / sr;
    if (gap < kChordWindowSec)
    {
      return; // part of the same chord gesture: only the first note counts
    }
    if (gap > kPhraseTimeoutSec)
    {
      mPhraseCount = 0; // long silence: new phrase
    }
  }
  mLastNoteOnClock = now;

  const int degree = mChord.PhraseDegree(note);
  if (degree < 0)
  {
    return; // off-scale note that the policy doesn't snap
  }

  if (mPhraseCount == 0)
  {
    mPhraseTonicNote = note - mChord.DegreeSemitones(degree);
  }
  if (mPhraseCount == 3)
  {
    // Keep the last three notes
    mPhrase[0] = mPhrase[1];
    mPhrase[1] = mPhrase[2];
    mPhraseCount = 2;
  }
  mPhrase[mPhraseCount++] = degree;

  // New phrase content: same seed gives the same proposals; recent proposals are forgotten
  mProg.Reseed(static_cast<uint32_t>(GetParam(kSeed)->Int()), mPhrase.data(), mPhraseCount);

  if (mPhraseCount >= 2)
  {
    // Short pause (counted from the last key release) in case a third note follows;
    // with three notes there is nothing more to wait for, so the pause is short.
    const double pause = GetParam(kPropPause)->Value();
    mPropWaitTarget = ((mPhraseCount >= 3) ? std::min(pause, 0.25) : pause) * sr;
    mPropCountdown = mPropWaitTarget;
    mPropState = kPropWaiting;
  }
}

void Markov::ReleaseProposalChord(int sampleOffset)
{
  for (int i = 0; i < mPropChord.count; ++i)
  {
    ReleaseNote(mPropChord.notes[i], sampleOffset);
  }
  mPropChord.count = 0;
}

void Markov::StopProposal(int sampleOffset)
{
  ReleaseProposalChord(sampleOffset);
  mPropState = kPropIdle;
}

void Markov::PlayProposalChord(const prog::ProgChord& pc, int sampleOffset)
{
  ChordEngine::Chord chord;
  const bool ok = (pc.degree >= 0)
    ? mChord.BuildDegree(pc.degree, mPhraseTonicNote, chord, &mLeadChord)
    : mChord.BuildChromatic(pc.rootSemis, pc.quality, mPhraseTonicNote, chord, &mLeadChord);

  mPropChord.count = 0;
  if (!ok)
  {
    return;
  }

  // Arp output: make sure the step clock fires right away when the pool was empty
  if (mOutputMode == kOutArp && mArp.GetActiveKeyCount() == 0 && mActiveNote < 0)
  {
    mSamplesUntilStep = static_cast<double>(std::max(0, sampleOffset));
  }

  mPropChord = chord;
  for (int i = 0; i < chord.count; ++i)
  {
    AcquireNote(chord.notes[i], mLastVelocity, sampleOffset);
  }
}

void Markov::StartProposal(int sampleOffset)
{
  prog::Engine::Context ctx;
  ctx.scale = GetParam(kChordScale)->Int();
  ctx.tag = GetParam(kMood)->Int();
  ctx.temperature = GetParam(kCreativity)->Value();
  ctx.genLength = GetParam(kPropLength)->Int();

  if (!mProg.Propose(mPhrase.data(), mPhraseCount, ctx, mProposal) || mProposal.length <= 0)
  {
    mPropState = kPropIdle;
    return;
  }

  mPropIndex = 0;
  mPropState = kPropPlaying;
  PlayProposalChord(mProposal.chords[0], sampleOffset);
}

void Markov::AdvanceProposal(int sampleOffset, double chordSamples)
{
  ReleaseProposalChord(sampleOffset);
  mPropIndex = (mPropIndex + 1) % std::max(1, mProposal.length); // the audition loops
  PlayProposalChord(mProposal.chords[mPropIndex], sampleOffset);
  mPropCountdown = chordSamples;
}

void Markov::TickProposal(int nFrames)
{
  if (mPropState == kPropIdle)
  {
    return;
  }
  if (!GetParam(kPropEnable)->Bool())
  {
    StopProposal(0);
    return;
  }

  const double chordSamples = std::max(1.0, GetParam(kPropChordSec)->Value() * GetSampleRate());

  int pos = 0;
  while (pos < nFrames && mPropState != kPropIdle)
  {
    const int remaining = nFrames - pos;

    if (mPropState == kPropWaiting)
    {
      if (mKeysDown > 0)
      {
        mPropCountdown = mPropWaitTarget; // the pause counts from the last key release
        return;
      }
      if (mPropCountdown > remaining)
      {
        mPropCountdown -= remaining;
        return;
      }
      const double used = std::ceil(mPropCountdown);
      pos += static_cast<int>(used);
      StartProposal(std::min(pos, nFrames - 1));
      mPropCountdown = chordSamples - (used - mPropCountdown); // carry the fractional overshoot
    }
    else
    {
      if (mPropCountdown > remaining)
      {
        mPropCountdown -= remaining;
        return;
      }
      const double used = std::ceil(mPropCountdown);
      pos += static_cast<int>(used);
      AdvanceProposal(std::min(pos, nFrames - 1), chordSamples - (used - mPropCountdown));
    }
  }
}

void Markov::ProcessMidiMsg(const IMidiMsg& msg)
{
  FlushIfPending();
  SyncChordParams();

  const int status = msg.StatusMsg();
  const int note = msg.NoteNumber();
  const int vel = msg.Velocity();
  const int offset = std::max(0, msg.mOffset);

  if (status == IMidiMsg::kNoteOn && vel > 0)
  {
    HandleKeyOn(note, vel, offset);
  }
  else if (status == IMidiMsg::kNoteOff || (status == IMidiMsg::kNoteOn && vel == 0))
  {
    HandleKeyOff(note, offset);
  }
  else
  {
    // Pass through non-note MIDI messages (CC, pitch bend, etc.)
    SendMidiMsg(msg);
  }
}

void Markov::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  const int nChans = NOutChansConnected();
  const int nInChans = NInChansConnected();
  const double sr = GetSampleRate();

  FlushIfPending();
  SyncChordParams();
  ApplyOutputMode(GetParam(kOutputMode)->Int());

  // Block start time for the next ProcessMidiMsg calls (see CollectPhraseNote)
  mClock += nFrames;

  // Reject: any toggle of the Reject switch asks for another proposal
  const bool reject = GetParam(kReject)->Bool();
  if (reject != mLastReject)
  {
    mLastReject = reject;
    if (mPropState == kPropPlaying && GetParam(kPropEnable)->Bool())
    {
      StopProposal(0);
      StartProposal(0);
      mPropCountdown = std::max(1.0, GetParam(kPropChordSec)->Value() * sr);
    }
  }

  TickProposal(nFrames);

  // Pass audio straight through
  for (int s = 0; s < nFrames; ++s)
  {
    for (int c = 0; c < nChans; ++c)
    {
      if (outputs[c])
      {
        outputs[c][s] = (c < nInChans && inputs[c]) ? inputs[c][s] : 0.0;
      }
    }
  }

  // Block output is fully event-driven (see ProcessMidiMsg); only Arp needs the step clock
  if (mOutputMode != kOutArp)
  {
    return;
  }

  const double rateHz = std::max(0.1, GetParam(kRateHz)->Value());
  const double stepDurationSec = 1.0 / rateHz;
  const double stepSamples = stepDurationSec * sr;
  const double gateRatio = std::clamp(GetParam(kGateRatio)->Value(), 0.05, 0.98);

  // Push parameters into the arp once per block (all allocation-free)
  mArp.SetMode(static_cast<Arpeggiator::Mode>(GetParam(kMode)->Int()));
  mArp.SetOctaves(GetParam(kOctaves)->Int());
  mArp.SetLatch(GetParam(kLatch)->Bool());
  mArp.SetSwing(GetParam(kSwing)->Value());

  {
    const bool euclidOn = GetParam(kEuclidEnabled)->Bool();
    const int euclidSteps = GetParam(kEuclidSteps)->Int();
    const int euclidPulses = std::min(GetParam(kEuclidPulses)->Int(), euclidSteps);
    const int euclidRot = GetParam(kEuclidRotation)->Int();
    mArp.SetEuclidean(euclidPulses, euclidSteps, euclidRot, euclidOn);
  }

  for (int s = 0; s < nFrames; ++s)
  {
    // 1. Scheduled note-off at exact sample offset `s`
    if (mActiveNote >= 0)
    {
      mRemainingGateSamples -= 1.0;
      if (mRemainingGateSamples <= 0.0)
      {
        SendNoteOffNow(s);
      }
    }

    // 2. Trigger a step when due
    if (mSamplesUntilStep <= 0.0)
    {
      const Arpeggiator::StepResult step = mArp.NextStep(stepDurationSec);

      if (step.poolEmpty)
      {
        // Nothing held or latched: stop any sounding note and wait one step
        SendNoteOffNow(s);
        mSamplesUntilStep = stepSamples;
      }
      else
      {
        // Swing offset is signed: even steps lengthen the interval, odd steps shorten it
        const double nextStepSamples = std::max(1.0, stepSamples + step.swingDelaySec * sr);

        if (step.hasNote && step.note >= 0 && step.note <= 127)
        {
          // Cut a still-sounding note one sample earlier so the off precedes the new on
          if (mActiveNote >= 0)
          {
            SendNoteOffNow(std::max(0, s - 1));
          }

          SendNoteOnRaw(step.note, mLastVelocity, s);

          mActiveNote = step.note;
          // Gate is a fraction of the actual interval to the next step (swing-aware)
          mRemainingGateSamples = std::max(1.0, nextStepSamples * gateRatio);
        }

        // Rests (closed Euclidean gate) take this path too, so timing and swing stay exact.
        // += keeps the fractional remainder, so there is no drift.
        mSamplesUntilStep += nextStepSamples;
      }
    }

    mSamplesUntilStep -= 1.0;
  }
}
