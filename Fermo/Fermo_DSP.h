#pragma once

#include "MidiSynth.h"
#include "Oscillator.h"
#include "ADSREnvelope.h"
#include "Smoothers.h"
#include "LFO.h"
#include "FermoPM.h"

#include <algorithm>
#include <atomic>
#include <cassert>

using namespace iplug;

enum EModulations
{
  kModGainSmoother = 0,
  kModSustainSmoother,
  kModModSustainSmoother, // sustain of the envelope of operator 2
  kModLFO,
  kNumModulations,
};

template<typename T>
class FermoDSP
{
public:
#pragma mark - Voice
  class Voice : public SynthVoice
  {
  public:
    Voice(const fermo::PMParams* pParams)
    : mAMPEnv("gain", [&](){ mPM.ResetPhases(); }) // called when a retriggered envelope is at zero. Capture ok on RT thread?
    , mModEnv("mod")
    , mParams(pParams)
    {
//      DBGMSG("new Voice: %i control inputs.\n", static_cast<int>(mInputs.size()));
    }

    bool GetBusy() const override
    {
      return mAMPEnv.GetBusy();
    }

    void Trigger(double level, bool isRetrigger) override
    {
      if(isRetrigger)
      {
        // the phases are reset by the amp envelope when it is at zero, so a retrigger does not click
        mAMPEnv.Retrigger(level);
        mModEnv.Retrigger(level);
      }
      else
      {
        mPM.SetParams(*mParams, true); // start from the current values, not from where the last note left them
        mPM.Reset();
        mAMPEnv.Start(level);
        mModEnv.Start(level); // velocity opens up the modulation
      }
    }
    
    void Release() override
    {
      mAMPEnv.Release();
      mModEnv.Release();
    }

    void ProcessSamplesAccumulating(T** inputs, T** outputs, int nInputs, int nOutputs, int startIdx, int nFrames) override
    {
      // inputs to the synthesizer can just fetch a value every block, like this:
//      double gate = mInputs[kVoiceControlGate].endValue;
      double pitch = mInputs[kVoiceControlPitch].endValue;
      double pitchBend = mInputs[kVoiceControlPitchBend].endValue;

      // or write the entire control ramp to a buffer, like this, to get sample-accurate ramps:
      mInputs[kVoiceControlTimbre].Write(mTimbreBuffer.Get(), startIdx, nFrames);
      mInputs[kVoiceControlPressure].Write(mPressureBuffer.Get(), startIdx, nFrames);
      
      // convert from "1v/oct" pitch space to frequency in Hertz
      double noteFreq = 440. * pow(2., pitch + pitchBend + inputs[kModLFO][0]);
      
      // the engine glides to the values of the parameters
      mPM.SetParams(*mParams);
      
      // make sound output for each output channel
      for(auto i = startIdx; i < startIdx + nFrames; i++)
      {
        // The three dimensions of an MPE note each do one thing that is easy to hear, and to measure:
        // pitch bend moves the pitch, timbre (CC74) adds to the modulation index, which makes the note brighter,
        // and pressure (channel aftertouch) raises the level, by 6dB at full pressure.
        const T timbre = mTimbreBuffer.Get()[i] * kTimbreIndexRadians;
        const T pressure = 1. + mPressureBuffer.Get()[i];
        const T ampEnv = mAMPEnv.Process(inputs[kModSustainSmoother][i]); // the level of operator 1
        const T modEnv = mModEnv.Process(inputs[kModModSustainSmoother][i]); // the level of operator 2
        outputs[0][i] += static_cast<T>(mPM.Tick(noteFreq, {ampEnv, modEnv}, timbre)) * pressure * mGain;
        outputs[1][i] = outputs[0][i];
      }
    }

    /** Fills in what the UI shows for this voice. Called on the audio thread, after the voices are processed. */
    void GetState(FermoVoiceState& state) const
    {
      state.busy = GetBusy();
      state.zone = mZone;
      state.channel = mChannel;
      // without the LFO, which modulates the pitch of every voice alike
      state.note = static_cast<float>(69. + 12. * (mInputs[kVoiceControlPitch].endValue + mInputs[kVoiceControlPitchBend].endValue));
      state.pressure = static_cast<float>(mInputs[kVoiceControlPressure].endValue);
      state.timbre = static_cast<float>(mInputs[kVoiceControlTimbre].endValue);
    }

    void SetSampleRateAndBlockSize(double sampleRate, int blockSize) override
    {
      mPM.SetSampleRate(sampleRate);
      mAMPEnv.SetSampleRate(sampleRate);
      mModEnv.SetSampleRate(sampleRate);
      
      mTimbreBuffer.Resize(blockSize);
      mPressureBuffer.Resize(blockSize);
    }

    void SetProgramNumber(int pgm) override
    {
      //TODO:
    }

    // this is called by the VoiceAllocator to set generic control values.
    void SetControl(int controlNumber, float value) override
    {
      //TODO:
    }

  public:
    static constexpr double kTimbreIndexRadians = 4.; // what full timbre adds to the modulation index

    fermo::PMEngine mPM;
    ADSREnvelope<T> mAMPEnv; // the level of operator 1
    ADSREnvelope<T> mModEnv; // the level of operator 2: its depth as a modulator, and its level in the parallel and cross algorithms

  private:
    const fermo::PMParams* mParams; // owned by FermoDSP, shared by all voices
    WDL_TypedBuf<float> mTimbreBuffer;
    WDL_TypedBuf<float> mPressureBuffer;
  };

public:
#pragma mark -
  /** @param nVoices The number of voices for zone 0, which plays all notes in basic MIDI mode, and the notes of the lower zone in MPE mode
   * @param nUpperZoneVoices The number of voices for zone 1, which only plays the notes of the MPE upper zone */
  FermoDSP(int nVoices, int nUpperZoneVoices = 0)
  {
    assert(nVoices + nUpperZoneVoices <= kMaxDisplayVoices);

    for (auto i = 0; i < nVoices; i++)
    {
      // add a voice to Zone 0.
      mSynth.AddVoice(new Voice(&mFM), 0);
    }

    for (auto i = 0; i < nUpperZoneVoices; i++)
    {
      // add a voice to Zone 1. A note is only played by the voices in its zone.
      mSynth.AddVoice(new Voice(&mFM), 1);
    }

    // some MidiSynth API examples:
    // mSynth.SetKeyToPitchFn([](int k){return (k - 69.)/24.;}); // quarter-tone scale
    // mSynth.SetNoteGlideTime(0.5); // portamento
  }

  void ProcessBlock(T** inputs, T** outputs, int nOutputs, int nFrames, double qnPos = 0., bool transportIsRunning = false, double tempo = 120.)
  {
    // clear outputs
    for(auto i = 0; i < nOutputs; i++)
    {
      memset(outputs[i], 0, nFrames * sizeof(T));
    }
    
    // MPE mode is changed here, rather than in SetParam(), because the synth reads its zones while it processes MIDI
    const int mpeRequest = mMPERequest.exchange(kMPENoRequest);

    // Only if the mode has to change: the zones may have been set up by an MPE Configuration Message, and should then be left alone
    if (mpeRequest == kMPEOn && !mSynth.IsMPEMode())
      mSynth.InitBasicMPE();
    else if (mpeRequest == kMPEOff && mSynth.IsMPEMode())
      mSynth.ExitMPE();

    mParamSmoother.ProcessBlock(mParamsToSmooth, mModulations.GetList(), nFrames);
    mLFO.ProcessBlock(mModulations.GetList()[kModLFO], nFrames, qnPos, transportIsRunning, tempo);
    mSynth.ProcessBlock(mModulations.GetList(), outputs, 0, nOutputs, nFrames);
    
    for(int s=0; s < nFrames;s++)
    {
      T smoothedGain = mModulations.GetList()[kModGainSmoother][s];
      outputs[0][s] *= smoothedGain;
      outputs[1][s] *= smoothedGain;
    }
  }

  void Reset(double sampleRate, int blockSize)
  {
    mSynth.SetSampleRateAndBlockSize(sampleRate, blockSize);
    mSynth.Reset();
    mLFO.SetSampleRate(sampleRate);
    mModulationsData.Resize(blockSize * kNumModulations);
    mModulations.Empty();
    
    for(int i = 0; i < kNumModulations; i++)
    {
      mModulations.Add(mModulationsData.Get() + (blockSize * i));
    }
  }

  void ProcessMidiMsg(const IMidiMsg& msg)
  {
    mSynth.AddMidiMsgToQueue(msg);
  }

  /** Fills in what the UI shows: the MPE zones, and the state of each voice. Call on the audio thread. */
  void GetDisplayData(FermoDisplayData& data)
  {
    data.mpe = mSynth.IsMPEMode();
    data.lowerZoneChannels = mSynth.NMPEMemberChannels(false);
    data.upperZoneChannels = mSynth.NMPEMemberChannels(true);
    data.nVoices = std::min(static_cast<int>(mSynth.NVoices()), kMaxDisplayVoices);

    for (int v = 0; v < data.nVoices; v++)
      static_cast<Voice*>(mSynth.GetVoice(v))->GetState(data.voices[v]);
  }

  void SetParam(int paramIdx, double value)
  {
    using EEnvStage = ADSREnvelope<sample>::EStage;
    
    switch (paramIdx) {
      case kParamNoteGlideTime:
        mSynth.SetNoteGlideTime(value / 1000.);
        break;
      case kParamGain:
        mParamsToSmooth[kModGainSmoother] = (T) value / 100.;
        break;
      case kParamSustain:
        mParamsToSmooth[kModSustainSmoother] = (T) value / 100.;
        break;
      case kParamAttack:
      case kParamDecay:
      case kParamRelease:
      {
        EEnvStage stage = static_cast<EEnvStage>(EEnvStage::kAttack + (paramIdx - kParamAttack));
        mSynth.ForEachVoice([stage, value](SynthVoice& voice) {
          dynamic_cast<FermoDSP::Voice&>(voice).mAMPEnv.SetStageTime(stage, value);
        });
        break;
      }
      case kParamAlgorithm:
        mFM.algorithm = value;
        break;
      case kParamOp1Coarse:
      case kParamOp1Fine:
      case kParamOp2Coarse:
      case kParamOp2Fine:
      {
        const int op = (paramIdx == kParamOp1Coarse || paramIdx == kParamOp1Fine) ? 0 : 1;

        if (paramIdx == kParamOp1Coarse || paramIdx == kParamOp2Coarse)
          mCoarse[op] = static_cast<int>(std::lround(value));
        else
          mFineCents[op] = value;

        mFM.ratio[op] = fermo::PMParams::MakeRatio(mCoarse[op], mFineCents[op]);
        break;
      }
      case kParamIndex:
        mFM.index = kMaxIndexRadians * (value / 100.) * (value / 100.);
        break;
      case kParamOp1Feedback:
      case kParamOp2Feedback:
        mFM.feedback[paramIdx == kParamOp1Feedback ? 0 : 1] = kMaxFeedbackCycles * (value / 100.) * (value / 100.);
        break;
      case kParamQuality:
        mFM.oversample = 1 << static_cast<int>(value); // 1x, 2x, 4x
        break;
      case kParamModSustain:
        mParamsToSmooth[kModModSustainSmoother] = (T) value / 100.;
        break;
      case kParamModAttack:
      case kParamModDecay:
      case kParamModRelease:
      {
        EEnvStage stage = static_cast<EEnvStage>(EEnvStage::kAttack + (paramIdx - kParamModAttack));
        mSynth.ForEachVoice([stage, value](SynthVoice& voice) {
          dynamic_cast<FermoDSP::Voice&>(voice).mModEnv.SetStageTime(stage, value);
        });
        break;
      }
      case kParamMPE:
        // The synth also enters and leaves MPE mode by itself, when it gets an MPE Configuration Message (RPN 6)
        mMPERequest = value > 0.5 ? kMPEOn : kMPEOff;
        break;
      case kParamLFODepth:
        mLFO.SetScalar(value / 100.);
        break;
      case kParamLFORateTempo:
        mLFO.SetQNScalarFromDivision(static_cast<int>(value));
        break;
      case kParamLFORateHz:
        mLFO.SetFreqCPS(value);
        break;
      case kParamLFORateMode:
        mLFO.SetRateMode(value > 0.5);
        break;
      case kParamLFOShape:
        mLFO.SetShape(static_cast<int>(value));
        break;
      default:
        break;
    }
  }
  
public:
  MidiSynth mSynth { VoiceAllocator::kPolyModePoly, MidiSynth::kDefaultBlockSize };
  WDL_TypedBuf<T> mModulationsData; // Sample data for global modulations (e.g. smoothed sustain)
  WDL_PtrList<T> mModulations; // Ptrlist for global modulations
  LogParamSmooth<T, kNumModulations> mParamSmoother;
  sample mParamsToSmooth[kNumModulations] = {};
  LFO<T> mLFO;
  fermo::PMParams mFM; // the FM parameters, read by every voice

private:
  static constexpr double kMaxIndexRadians = 16.; // modulation index at 100%
  static constexpr double kMaxFeedbackCycles = 1.; // feedback, in cycles of phase, at 100%
  int mCoarse[fermo::kNumOps] = {1, 2};
  double mFineCents[fermo::kNumOps] = {0., 0.};
  enum EMPERequest { kMPENoRequest = -1, kMPEOff, kMPEOn };
  std::atomic<int> mMPERequest {kMPENoRequest};
};
