#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "IControls.h"
#include "FermoPM.h"

const int kNumPresets = 1;

enum EParams
{
  kParamGain = 0,
  kParamNoteGlideTime,
  kParamAttack,
  kParamDecay,
  kParamSustain,
  kParamRelease,
  kParamLFOShape,
  kParamLFORateHz,
  kParamLFORateTempo,
  kParamLFORateMode,
  kParamLFODepth,
  kParamMPE,
  // FM engine
  kParamAlgorithm,
  kParamOp1Coarse,
  kParamOp1Fine,
  kParamOp2Coarse,
  kParamOp2Fine,
  kParamIndex,
  kParamOp1Feedback,
  kParamOp2Feedback,
  kParamQuality,
  // envelope of operator 2 (operator 1 uses the amp envelope above)
  kParamModAttack,
  kParamModDecay,
  kParamModSustain,
  kParamModRelease,
  kNumParams
};

#include "Fermo_MPEDisplay.h"

#if IPLUG_DSP
// will use EParams in Fermo_DSP.h
#include "Fermo_DSP.h"
#endif

enum EControlTags
{
  kCtrlTagMeter = 0,
  kCtrlTagLFOVis,
  kCtrlTagScope,
  kCtrlTagRTText,
  kCtrlTagKeyboard,
  kCtrlTagBender,
  kCtrlTagMPEDisplay,
  kNumCtrlTags
};

using namespace iplug;
using namespace igraphics;

class Fermo final : public Plugin
{
public:
  Fermo(const InstanceInfo& info);

#if IPLUG_DSP // http://bit.ly/2S64BDd
public:
  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;
  void ProcessMidiMsg(const IMidiMsg& msg) override;
  void OnReset() override;
  void OnParamChange(int paramIdx) override;
  void OnParamChangeUI(int paramIdx, EParamSource source) override;
  void OnIdle() override;
  bool OnMessage(int msgTag, int ctrlTag, int dataSize, const void* pData) override;
  void SendMidiMsgFromDelegate(const IMidiMsg& msg) override;

private:
  FermoDSP<sample> mDSP {16, 8}; // 16 voices, and 8 more that only play the notes of the MPE upper zone
  IPeakAvgSender<2> mMeterSender;
  ISender<1> mLFOVisSender;
  FermoDisplaySender mDisplaySender;
  int mSamplesSinceDisplayUpdate = 0;
  bool mSynthWasMPE = false;
  bool mHasMPEZone[2] = {}; // whether the synth has an MPE lower zone, and an upper zone
#endif
};
