#pragma once

#include "Arpeggiator.h"
#include "ChordEngine.h"
#include "ProgressionEngine.h"
#include "IPlug_include_in_plug_hdr.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

enum EArpParams
{
  kRateHz = 0,
  kGateRatio,
  kMode,
  kOctaves,
  kLatch,
  kSwing,
  kEuclidEnabled,
  kEuclidSteps,
  kEuclidPulses,
  kEuclidRotation,
  // Chord generation
  kInputMode,
  kOutputMode,
  kChordSource,
  kChordQuality,
  kChordKey,
  kChordScale,
  kChordComplexity,
  kOffScale,
  kLearnKey,
  // Voicing
  kInversion,
  kSpread,
  kBassNote,
  kVoiceLeading,
  // Progression proposals
  kPropEnable,
  kMood,
  kCreativity,
  kPropLength,
  kPropChordSec,
  kPropPause,
  kSeed,
  kReject,
  kNumArpParams
};

enum EInputMode
{
  kInAsPlayed = 0,
  kInChordify
};

// Pulse is planned: append it as value 2 so Block/Arp values stay stable
enum EOutputMode
{
  kOutBlock = 0,
  kOutArp
};

class Markov final : public iplug::Plugin
{
public:
  Markov(const iplug::InstanceInfo& info);

  void ProcessMidiMsg(const iplug::IMidiMsg& msg) override;
  void ProcessBlock(iplug::sample** inputs, iplug::sample** outputs, int nFrames) override;
  void OnReset() override;
  void OnIdle() override;

private:
  // Raw MIDI helpers
  void SendNoteOnRaw(int note, int velocity, int sampleOffset);
  void SendNoteOffRaw(int note, int sampleOffset);
  void SendNoteOffNow(int sampleOffset); // the arp's single active note
  void SendAllNotesOff(int sampleOffset);
  bool HasAnyActiveNotes() const;

  // State management
  void FlushIfPending();
  void SyncChordParams();
  void ApplyOutputMode(int newMode);

  // Input key -> chord -> reference-counted output notes
  void HandleKeyOn(int note, int velocity, int sampleOffset);
  void HandleKeyOff(int note, int sampleOffset);
  void AcquireNote(int note, int velocity, int sampleOffset);
  void ReleaseNote(int note, int sampleOffset);

  // Progression proposals (block 1: audition on an internal clock)
  void CollectPhraseNote(int note, int sampleOffset);
  void TickProposal(int nFrames);
  void StartProposal(int sampleOffset);
  void AdvanceProposal(int sampleOffset, double chordSamples);
  void PlayProposalChord(const prog::ProgChord& chord, int sampleOffset);
  void ReleaseProposalChord(int sampleOffset);
  void StopProposal(int sampleOffset);

  bool mFlushPending = false;

  Arpeggiator mArp;
  ChordEngine mChord;

  // Applied (audio-thread) copies of mode settings
  bool mChordify = false;
  int mOutputMode = kOutArp;
  int mLastKeyParam = -1;
  int mLastVelocity = 100;

  // One record per physical input key: exactly the notes it generated, so that
  // note-off releases the right notes even if key/scale/mode changed while held.
  std::array<ChordEngine::Chord, 128> mKeyChord{};
  std::array<bool, 128> mKeyDown{};
  int mKeysDown = 0;

  // Closed voicing of the last chord generated; persists after keys are released so the
  // next chord can lead from it. Cleared on reset (count = 0).
  ChordEngine::Chord mLeadChord{};

  // Progression proposals
  enum EPropState { kPropIdle = 0, kPropWaiting, kPropPlaying };
  prog::Engine mProg;
  prog::Proposal mProposal;
  ChordEngine::Chord mPropChord{};     // notes currently sounding for the proposal
  int mPropState = kPropIdle;
  int mPropIndex = 0;
  double mPropCountdown = 0.0;         // samples until the pause ends / the next chord
  double mPropWaitTarget = 0.0;        // pause length in samples (restarts while keys are held)
  std::array<int, 3> mPhrase{};        // last played degrees (up to 3)
  int mPhraseCount = 0;
  int mPhraseTonicNote = 60;           // MIDI note of the tonic, anchors the proposal's register
  int64_t mClock = 0;                  // samples at the start of the block being handled
  int64_t mLastNoteOnClock = -1;
  bool mLastReject = false;

  // How many held input keys currently want each output note (C major and A minor share C and E)
  std::array<uint8_t, 128> mNoteRef{};

  // Learn key: audio thread posts the learned pitch class, OnIdle (UI thread) syncs the parameters
  std::atomic<int> mLearnedPc{ -1 };
  bool mLearnLatched = false;

  // Sample counters for step clock, swing delay, and note gate length (Arp output)
  double mSamplesUntilStep = 0.0;
  int mActiveNote = -1;
  double mRemainingGateSamples = 0.0;
};
