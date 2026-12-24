#import <Cocoa/Cocoa.h>
#import <AudioUnit/AUCocoaUIView.h>
#include <AudioToolbox/AudioUnitUtilities.h>
#include <atomic>
#include <AudioUnitSDK/AUEffectBase.h>
#include "Params.hpp"
#include "Diag.hpp"
#ifdef MR_DIAG
#define MR_D(...) __VA_ARGS__
#else
#define MR_D(...)
#endif

static const AudioUnitPropertyID kMRProp_Engine = 64000;   // in-process pointer to the engine, for the editor's curves
static const AudioUnitPropertyID kMRProp_RtHold = 64001;   // in-process pointer to RtHold, for the editor's RT button
typedef std::atomic<int> RtHold;
#define MR_STR2(x) #x
#define MR_STR(x) MR_STR2(x)
#ifndef MR_VERSION
#define MR_VERSION 1
#endif
#define MR_CAT2(a, b) a##b
#define MR_CAT(a, b) MR_CAT2(a, b)
#define MRView MR_CAT(MantraResonanceView_v, MR_VERSION)
#define MRFactory MR_CAT(MantraResonanceViewFactory_v, MR_VERSION)

class MantraResonance : public ausdk::AUEffectBase {
public:
    explicit MantraResonance(AudioComponentInstance ci) : ausdk::AUEffectBase(ci, true) {
        CreateElements();
        SetNumberOfElements(kAudioUnitScope_Input, 2);      // input 0: the sound; input 1: the sidechain (key), optional
        SetInputName(0, CFSTR("Input")); SetInputName(1, CFSTR("Sidechain"));
        Globals()->UseIndexedParameters(mr::kNumParams);
        for (int i = 0; i < mr::kNumParams; ++i) Globals()->SetParameter((AudioUnitParameterID)i, (AudioUnitParameterValue)mr::defaultNorm(i));
        engine.prepare(48000.0, 2);
    }

    OSStatus Initialize() override {
        OSStatus r = ausdk::AUEffectBase::Initialize();
        MR_D(diag.say("Initialize result=%d rate=%.0f inputs=%u in0=%u in1=%u active1=%d", (int)r, GetSampleRate(), (unsigned)Inputs().GetNumberOfElements(), (unsigned)Input(0).GetStreamFormat().mChannelsPerFrame, (unsigned)Input(1).GetStreamFormat().mChannelsPerFrame, Input(1).IsActive());)
        if (r == noErr) engine.prepare(GetSampleRate(), (int)GetNumberOfChannels());
        return r;
    }
    OSStatus Reset(AudioUnitScope inScope, AudioUnitElement inElement) override {
        engine.reset();
        return ausdk::AUEffectBase::Reset(inScope, inElement);
    }
    int LatencySamples() {
        return mr::Engine::latencyFor(GetSampleRate(), Globals()->GetParameter(mr::pLinearPhase) >= 0.5f, Globals()->GetParameter(mr::pLowLatency) >= 0.5f);
    }
    Float64 GetLatency() AUSDK_RTSAFE override { return (Float64)LatencySamples() / GetSampleRate(); }
    Float64 GetTailTime() AUSDK_RTSAFE override { return (Float64)(LatencySamples() + 2304) / GetSampleRate(); }
    OSStatus SetParameter(AudioUnitParameterID inID, AudioUnitScope inScope, AudioUnitElement inElement, AudioUnitParameterValue inValue, UInt32 inBufferOffsetInFrames) AUSDK_RTSAFE override {
        const int before = LatencySamples();
        OSStatus r = ausdk::AUEffectBase::SetParameter(inID, inScope, inElement, inValue, inBufferOffsetInFrames);
        if (r == noErr && inScope == kAudioUnitScope_Global && (inID == (AudioUnitParameterID)mr::pLinearPhase || inID == (AudioUnitParameterID)mr::pLowLatency) && LatencySamples() != before)
            PropertyChanged(kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0);
        if (r == noErr && inScope == kAudioUnitScope_Global && inID == (AudioUnitParameterID)mr::pLowLatency && inValue < 0.5f) rtHold = -1;   // real time ended, by whichever hand
        return r;
    }
    OSStatus RestoreState(CFPropertyListRef inData) override { rtHold = -1; return ausdk::AUEffectBase::RestoreState(inData); }
    bool SupportsTail() AUSDK_RTSAFE override { return true; }
    UInt32 SupportedNumChannels(const AUChannelInfo** outInfo) override {
        static const AUChannelInfo info[2] = {{1, 1}, {2, 2}};
        if (outInfo) *outInfo = info;
        return 2;
    }

    OSStatus GetParameterInfo(AudioUnitScope inScope, AudioUnitParameterID inID, AudioUnitParameterInfo& info) override {
        if (inScope != kAudioUnitScope_Global) return kAudioUnitErr_InvalidScope;
        if (inID >= (AudioUnitParameterID)mr::kNumParams) return kAudioUnitErr_InvalidParameter;
        std::memset(&info, 0, sizeof(info));
        info.flags = kAudioUnitParameterFlag_IsReadable | kAudioUnitParameterFlag_IsWritable | kAudioUnitParameterFlag_ValuesHaveStrings;
        CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, mr::paramName((int)inID).c_str(), kCFStringEncodingUTF8);
        FillInParameterName(info, name, true);
        info.unit = kAudioUnitParameterUnit_Generic;
        info.minValue = 0.f; info.maxValue = 1.f; info.defaultValue = (AudioUnitParameterValue)mr::defaultNorm((int)inID);
        return noErr;
    }

    OSStatus GetPropertyInfo(AudioUnitPropertyID inID, AudioUnitScope inScope, AudioUnitElement inElement, UInt32& outDataSize, bool& outWritable) override {
        if (inScope == kAudioUnitScope_Global) {
            switch (inID) {
                case kAudioUnitProperty_CocoaUI: outDataSize = sizeof(AudioUnitCocoaViewInfo); outWritable = false; return noErr;
                case kAudioUnitProperty_ParameterStringFromValue: outDataSize = sizeof(AudioUnitParameterStringFromValue); outWritable = false; return noErr;
                case kAudioUnitProperty_ParameterValueFromString: outDataSize = sizeof(AudioUnitParameterValueFromString); outWritable = false; return noErr;
                case kMRProp_Engine: case kMRProp_RtHold: outDataSize = sizeof(void*); outWritable = false; return noErr;
                default: break;
            }
        }
        return ausdk::AUEffectBase::GetPropertyInfo(inID, inScope, inElement, outDataSize, outWritable);
    }

    OSStatus GetProperty(AudioUnitPropertyID inID, AudioUnitScope inScope, AudioUnitElement inElement, void* outData) override {
        if (inScope == kAudioUnitScope_Global) {
            switch (inID) {
                case kAudioUnitProperty_CocoaUI: {
                    CFBundleRef bundle = CFBundleGetBundleWithIdentifier(CFSTR("community.auroville.mantraresonance"));
                    if (bundle == nullptr) return kAudioUnitErr_InvalidProperty;
                    AudioUnitCocoaViewInfo* info = static_cast<AudioUnitCocoaViewInfo*>(outData);
                    info->mCocoaAUViewBundleLocation = CFBundleCopyBundleURL(bundle);
                    info->mCocoaAUViewClass[0] = CFStringCreateWithCString(kCFAllocatorDefault, MR_STR(MRFactory), kCFStringEncodingUTF8);
                    return noErr;
                }
                case kAudioUnitProperty_ParameterStringFromValue: {
                    AudioUnitParameterStringFromValue* p = static_cast<AudioUnitParameterStringFromValue*>(outData);
                    if (p->inParamID >= (AudioUnitParameterID)mr::kNumParams) return kAudioUnitErr_InvalidParameter;
                    double x = p->inValue ? (double)*p->inValue : (double)Globals()->GetParameter(p->inParamID);
                    p->outString = CFStringCreateWithCString(kCFAllocatorDefault, mr::textOf((int)p->inParamID, x).c_str(), kCFStringEncodingUTF8);
                    return noErr;
                }
                case kAudioUnitProperty_ParameterValueFromString: {
                    AudioUnitParameterValueFromString* p = static_cast<AudioUnitParameterValueFromString*>(outData);
                    if (p->inParamID >= (AudioUnitParameterID)mr::kNumParams || p->inString == nullptr) return kAudioUnitErr_InvalidParameter;
                    char buf[64] = {0}; CFStringGetCString(p->inString, buf, sizeof buf, kCFStringEncodingUTF8);
                    p->outValue = (AudioUnitParameterValue)valueFromText((int)p->inParamID, buf);
                    return noErr;
                }
                case kMRProp_Engine: *static_cast<void**>(outData) = &engine; return noErr;
                case kMRProp_RtHold: *static_cast<void**>(outData) = &rtHold; return noErr;
                default: break;
            }
        }
        return ausdk::AUEffectBase::GetProperty(inID, inScope, inElement, outData);
    }

    void SetInputName(UInt32 element, CFStringRef name) { Input(element).SetName(name); }

    OSStatus Render(AudioUnitRenderActionFlags& ioActionFlags, const AudioTimeStamp& inTimeStamp, UInt32 nFrames) AUSDK_RTSAFE override {
        mKeyCh = 0; mKeyPos = 0;
        MR_D(int why = mr::wSwitchOff; ++diag.blocks; diag.frames = (int)nFrames; diag.sw = Globals()->GetParameter(mr::pSidechain); diag.elements = (int)Inputs().GetNumberOfElements();)
        const bool wanted = Globals()->GetParameter(mr::pSidechain) >= 0.5f;
        auto key = GetInputOrError(1);
        MR_D(diag.inputType = !key ? -1 : (*key).IsCallback() ? 2 : (*key).HasConnection() ? 1 : 0; if (wanted) why = !key ? mr::wNoElement : mr::wInactive;)
        if (wanted && key && (*key).IsActive()) {
            AudioUnitRenderActionFlags f = 0;
            const OSStatus pulled = (*key).PullInput(f, inTimeStamp, 1, nFrames);
            MR_D(diag.lastErr = (int)pulled; why = pulled == noErr ? mr::wNoList : mr::wPullError; if (f & kAudioUnitRenderAction_OutputIsSilence) ++diag.silentFlag;)
            if (pulled == noErr) {
                auto list = (*key).GetBufferListOrError();
                if (list) {
                    AudioBufferList& b = *list;
                    const UInt32 nb = std::min<UInt32>(b.mNumberBuffers, (UInt32)mr::kMaxCh);
                    MR_D(diag.buffers = (int)b.mNumberBuffers; if (nb) { diag.bytes = (int)b.mBuffers[0].mDataByteSize; why = b.mBuffers[0].mData == nullptr ? mr::wNullData : b.mBuffers[0].mDataByteSize < nFrames * sizeof(float) ? mr::wShort : mr::wOk; })
                    for (UInt32 c = 0; c < nb; ++c) {
                        if (b.mBuffers[c].mData == nullptr || b.mBuffers[c].mDataByteSize < nFrames * sizeof(float)) { mKeyCh = 0; break; }
                        if (f & kAudioUnitRenderAction_OutputIsSilence) std::memset(b.mBuffers[c].mData, 0, nFrames * sizeof(float));
                        mKey[c] = static_cast<const float*>(b.mBuffers[c].mData); mKeyCh = (int)c + 1;
                    }
                }
            }
        }
        MR_D(++diag.why[why]; diag.keyCh = mKeyCh; for (int c = 0; c < mKeyCh; ++c) for (UInt32 i = 0; i < nFrames; ++i) mr::Diag::up(diag.peak, std::fabs(mKey[c][i]));)
        return ausdk::AUEffectBase::Render(ioActionFlags, inTimeStamp, nFrames);
    }

    OSStatus ProcessBufferLists(AudioUnitRenderActionFlags& ioActionFlags, const AudioBufferList& inBuffer, AudioBufferList& outBuffer, UInt32 n) AUSDK_RTSAFE override {
        const UInt32 nch = std::min<UInt32>(std::min(inBuffer.mNumberBuffers, outBuffer.mNumberBuffers), (UInt32)mr::kMaxCh);
        if (nch == 0) return noErr;
        mr::Settings s;
        mr::makeSettings(s, [this](int id) { return Globals()->GetParameter((AudioUnitParameterID)id); });
        const float* in[mr::kMaxCh]; float* out[mr::kMaxCh];
        for (UInt32 c = 0; c < nch; ++c) { in[c] = static_cast<const float*>(inBuffer.mBuffers[c].mData); out[c] = static_cast<float*>(outBuffer.mBuffers[c].mData); }
        MR_D(++diag.processed; for (UInt32 i = 0; i < n; ++i) mr::Diag::up(diag.mainPeak, std::fabs(in[0][i]));)
        const float* key[mr::kMaxCh] = {nullptr, nullptr};
        for (int c = 0; c < mKeyCh; ++c) key[c] = mKey[c] + mKeyPos;
        engine.process(in, out, (int)n, s, mKeyCh > 0 ? key : nullptr, mKeyCh);
        mKeyPos += n;
        ioActionFlags &= ~kAudioUnitRenderAction_OutputIsSilence;
        return noErr;
    }

    static double valueFromText(int id, const char* text) {
        std::string t(text);
        for (int i = 0; i <= 1000; ++i) if (mr::textOf(id, i / 1000.0) == t) return i / 1000.0;
        double v = std::atof(text);
        if (mr::kindOf(id) == mr::kFreq && (t.find("k") != std::string::npos)) v *= 1000.0;
        return std::fmin(std::fmax(mr::normOf(id, v), 0.0), 1.0);
    }

#ifdef MR_DIAG
    OSStatus SetInputCallback(UInt32 id, AudioUnitElement e, AURenderCallback proc, void* ref) override {
        const OSStatus r = ausdk::AUEffectBase::SetInputCallback(id, e, proc, ref); diag.say("SetInputCallback element=%u proc=%d result=%d initialized=%d", (unsigned)e, proc != nullptr, (int)r, IsInitialized()); return r;
    }
    OSStatus SetConnection(const AudioUnitConnection& c) override {
        const OSStatus r = ausdk::AUEffectBase::SetConnection(c); diag.say("SetConnection element=%u source=%d result=%d", (unsigned)c.destInputNumber, c.sourceAudioUnit != nullptr, (int)r); return r;
    }
    OSStatus ChangeStreamFormat(AudioUnitScope s, AudioUnitElement e, const AudioStreamBasicDescription& a, const AudioStreamBasicDescription& b) override {
        const OSStatus r = ausdk::AUEffectBase::ChangeStreamFormat(s, e, a, b); diag.say("ChangeStreamFormat scope=%u element=%u %.0f/%u -> %.0f/%u result=%d", (unsigned)s, (unsigned)e, a.mSampleRate, (unsigned)a.mChannelsPerFrame, b.mSampleRate, (unsigned)b.mChannelsPerFrame, (int)r); return r;
    }
    bool ValidFormat(AudioUnitScope s, AudioUnitElement e, const AudioStreamBasicDescription& f) override {
        const bool r = ausdk::AUEffectBase::ValidFormat(s, e, f); diag.say("ValidFormat scope=%u element=%u %.0f/%u -> %d initialized=%d", (unsigned)s, (unsigned)e, f.mSampleRate, (unsigned)f.mChannelsPerFrame, r, IsInitialized()); return r;
    }
    bool BusCountWritable(AudioUnitScope s) override { diag.say("BusCountWritable asked scope=%u -> 0", (unsigned)s); return false; }
    OSStatus SetProperty(AudioUnitPropertyID id, AudioUnitScope s, AudioUnitElement e, const void* d, UInt32 n) override {
        const OSStatus r = ausdk::AUEffectBase::SetProperty(id, s, e, d, n); diag.say("SetProperty id=%u scope=%u element=%u size=%u first=%u result=%d", (unsigned)id, (unsigned)s, (unsigned)e, (unsigned)n, (d && n >= 4) ? *static_cast<const UInt32*>(d) : 0u, (int)r); return r;
    }
    OSStatus ProcessMultipleBufferLists(AudioUnitRenderActionFlags& a, UInt32 n, UInt32 ni, const AudioBufferList** in, UInt32 no, AudioBufferList** out) AUSDK_RTSAFE override {
        ++diag.multiple; diag.buffers = (int)ni; return ausdk::AUEffectBase::ProcessMultipleBufferLists(a, n, ni, in, no, out);
    }
    mr::Diag diag{this};
#endif

    mr::Engine engine;
    RtHold rtHold{-1};
    const float* mKey[mr::kMaxCh] = {nullptr, nullptr}; int mKeyCh = 0; UInt32 mKeyPos = 0;
};

AUSDK_COMPONENT_ENTRY(ausdk::AUBaseFactory, MantraResonance)

namespace {
enum CtlType { cKnob, cBox, cToggle, cChoice, cSwitch2 };
struct Ctl { NSRect r; int param; CtlType type; const char* label; };
const CGFloat kW = 860, kH = 500, kLeft = 170, kTop = 34, kFoot = 38, kSide = 132, kBandBar = 30;
NSColor* rgb(int r, int g, int b, CGFloat a = 1.0) { return [NSColor colorWithSRGBRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:a]; }
}

@interface MRView : NSView {
    AudioUnit mAU;
    mr::Engine* mEngine;
    RtHold* mRtHold;
    NSTimer* mTimer;
    std::vector<Ctl> mCtls;
    int mDrag;        // index into mCtls while dragging, -1 none
    int mNode;        // band being dragged in the graph, -1 none
    int mSel;         // selected band, -1 none
    BOOL mSideOpen;
    NSPoint mLast;
    float mHold[mr::kDisp];
    int mPreset;      // the preset last chosen (its name is shown), 0 = Default
    int mAB;          // the active slot: 0 = a, 1 = b
    std::vector<float> mSlot[2];   // the knob positions kept for each slot (empty until first left)
}
- (instancetype)initWithAU:(AudioUnit)au;
@end

@implementation MRView

- (instancetype)initWithAU:(AudioUnit)au {
    self = [super initWithFrame:NSMakeRect(0, 0, kW, kH)];
    if (self) {
        mAU = au; mEngine = nullptr; mRtHold = nullptr; mDrag = -1; mNode = -1; mSel = -1; mSideOpen = YES; mPreset = 0; mAB = 0;
        for (int i = 0; i < mr::kDisp; ++i) mHold[i] = 0.f;
        void* p = nullptr; UInt32 sz = sizeof(p);
        if (AudioUnitGetProperty(mAU, kMRProp_Engine, kAudioUnitScope_Global, 0, &p, &sz) == noErr) mEngine = static_cast<mr::Engine*>(p);
        p = nullptr; sz = sizeof(p);
        if (AudioUnitGetProperty(mAU, kMRProp_RtHold, kAudioUnitScope_Global, 0, &p, &sz) == noErr) mRtHold = static_cast<RtHold*>(p);
        [self layoutControls];
        __weak MRView* weakSelf = self;
        mTimer = [NSTimer timerWithTimeInterval:1.0 / 30.0 repeats:YES block:^(NSTimer* t) { MRView* s = weakSelf; if (s) [s setNeedsDisplay:YES]; else [t invalidate]; }];
        [[NSRunLoop mainRunLoop] addTimer:mTimer forMode:NSRunLoopCommonModes];
    }
    return self;
}
- (void)dealloc { [mTimer invalidate]; }
- (void)viewDidMoveToWindow { if (self.window == nil) { [mTimer invalidate]; mTimer = nil; } }
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)e { return YES; }

- (double)get:(int)id {
    AudioUnitParameterValue v = 0; AudioUnitGetParameter(mAU, (AudioUnitParameterID)id, kAudioUnitScope_Global, 0, &v); return (double)v;
}
- (void)set:(int)id to:(double)x {
    x = std::fmin(std::fmax(x, 0.0), 1.0);
    AudioUnitParameter p = {mAU, (AudioUnitParameterID)id, kAudioUnitScope_Global, 0};
    AUParameterSet(NULL, NULL, &p, (AudioUnitParameterValue)x, 0);
    [self setNeedsDisplay:YES];
}

- (NSRect)rtRect { return NSMakeRect(kW - 264, 7, 104, 20); }
- (BOOL)rtOn { return [self get:mr::pLowLatency] >= 0.5 && [self get:mr::pLinearPhase] < 0.5; }
- (void)pressRT {
    if ([self rtOn]) {
        const int was = mRtHold ? mRtHold->load() : -1;    // nothing put aside (low latency was set by hand): both end off
        [self set:mr::pLowLatency to:(was >= 0 && (was & 1)) ? 1.0 : 0.0];
        [self set:mr::pLinearPhase to:(was >= 0 && (was & 2)) ? 1.0 : 0.0];
        if (mRtHold) *mRtHold = -1;
    } else {
        const int was = ([self get:mr::pLowLatency] >= 0.5 ? 1 : 0) | ([self get:mr::pLinearPhase] >= 0.5 ? 2 : 0);
        [self set:mr::pLinearPhase to:0.0]; [self set:mr::pLowLatency to:1.0];
        if (mRtHold) *mRtHold = was;
    }
}
- (void)drawRT {
    const BOOL on = [self rtOn]; NSRect r = [self rtRect]; NSString* t = @"RT";
    if (on) {
        Float64 lat = 0; UInt32 sz = sizeof(lat); AudioUnitGetProperty(mAU, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &lat, &sz);
        t = [NSString stringWithFormat:@"RT  ·  %.0f ms", lat * 1000.0];
    }
    [(on ? rgb(0x33, 0xD1, 0x7A) : rgb(255, 255, 255)) setFill]; [[NSBezierPath bezierPathWithRoundedRect:r xRadius:10 yRadius:10] fill];
    [self text:t at:NSMakePoint(r.origin.x, r.origin.y + 2) size:12 color:rgb(20, 20, 20) centeredIn:r.size.width];
}

- (NSRect)graphRect {
    CGFloat x = kLeft + 22 + (mSideOpen ? kSide : 0);
    return NSMakeRect(x, kTop + 18, kW - x - 34, kH - kTop - 18 - kFoot - kBandBar);
}

- (void)layoutControls {
    mCtls.clear();
    mCtls.push_back({NSMakeRect(40, 86, 90, 22), mr::pMode, cSwitch2, ""});
    mCtls.push_back({NSMakeRect(35, 132, 100, 100), mr::pDepth, cKnob, "depth"});
    mCtls.push_back({NSMakeRect(57, 282, 56, 56), mr::pDetail, cKnob, "detail"});
    mCtls.push_back({NSMakeRect(22, 388, 52, 52), mr::pAttack, cKnob, "attack"});
    mCtls.push_back({NSMakeRect(96, 388, 52, 52), mr::pRelease, cKnob, "release"});
    CGFloat fy = kH - kFoot + 8, fx = kLeft + 12;
    mCtls.push_back({NSMakeRect(fx, fy, 70, 22), mr::pBypass, cToggle, "bypass"});
    mCtls.push_back({NSMakeRect(fx + 76, fy, 62, 22), mr::pDelta, cToggle, "delta"});
    mCtls.push_back({NSMakeRect(fx + 190, fy, 62, 22), mr::pMix, cBox, "mix"});
    mCtls.push_back({NSMakeRect(fx + 300, fy, 70, 22), mr::pOutTrim, cBox, "out"});
    mCtls.push_back({NSMakeRect(fx + 440, fy, 80, 22), mr::pQuality, cChoice, "quality"});
    mCtls.push_back({NSMakeRect(fx + 530, fy, 104, 22), mr::pLowLatency, cToggle, "low latency"});
    mCtls.push_back({NSMakeRect(kLeft + 8, 7, 58, 20), mr::pSidechain, cToggle, "sidechain"});
    mCtls.push_back({NSMakeRect(kW - 150, 7, 110, 20), mr::pLinearPhase, cToggle, "linear phase"});
    if (mSideOpen) {
        CGFloat sx = kLeft + 26, y = kTop + 14; const CGFloat bw = 54, lh = 44;
        mCtls.push_back({NSMakeRect(sx, y, 112, 20), mr::pStereoMode, cSwitch2, "stereo"}); y += lh;
        mCtls.push_back({NSMakeRect(sx, y, bw, 20), mr::pStereoLink, cBox, "link"});
        mCtls.push_back({NSMakeRect(sx + bw + 4, y, bw, 20), mr::pStereoFocus, cBox, "focus"}); y += lh + 10;
        static const char* const tl[3] = {"detail tilt  low", "attack tilt  low", "release tilt  low"};
        for (int i = 0; i < 3; ++i) {
            mCtls.push_back({NSMakeRect(sx, y, bw, 20), mr::pDetailTiltLow + 2 * i, cBox, tl[i]});
            mCtls.push_back({NSMakeRect(sx + bw + 4, y, bw, 20), mr::pDetailTiltHigh + 2 * i, cBox, "      high"}); y += lh;
        }
        y += 10;
        mCtls.push_back({NSMakeRect(sx, y, bw, 20), mr::pMaxCut, cBox, "max cut"});
        mCtls.push_back({NSMakeRect(sx + bw + 4, y, bw, 20), mr::pWetTrim, cBox, "wet trim"});
    }
    if (mSel >= 0) {
        int o = mr::pBand0 + mSel * mr::kBandFields; NSRect g = [self graphRect]; CGFloat y = NSMaxY(g) + 5, x = g.origin.x;
        mCtls.push_back({NSMakeRect(x, y, 40, 20), o + mr::bEnabled, cToggle, "on"});
        mCtls.push_back({NSMakeRect(x + 46, y, 92, 20), o + mr::bShape, cChoice, ""});
        mCtls.push_back({NSMakeRect(x + 180, y, 70, 20), o + mr::bFreq, cBox, "freq"});
        mCtls.push_back({NSMakeRect(x + 296, y, 50, 20), o + mr::bDepth, cBox, "depth"});
        int shape = (int)mr::valueOf(o + mr::bShape, [self get:o + mr::bShape]);
        BOOL cut = (shape == mr::LowCut || shape == mr::HighCut);
        mCtls.push_back({NSMakeRect(x + 392, y, 50, 20), o + (cut ? mr::bSlope : mr::bQ), cBox, cut ? "slope" : "q"});
        mCtls.push_back({NSMakeRect(x + 484, y, 64, 20), o + mr::bFocus, cBox, "focus"});
        mCtls.push_back({NSMakeRect(x + 556, y, 54, 20), o + mr::bUsed, cToggle, "delete"});
    }
}

- (void)text:(NSString*)s at:(NSPoint)p size:(CGFloat)sz color:(NSColor*)c centeredIn:(CGFloat)w {
    NSDictionary* a = @{NSFontAttributeName: [NSFont systemFontOfSize:sz weight:NSFontWeightMedium], NSForegroundColorAttributeName: c};
    NSSize ts = [s sizeWithAttributes:a];
    [s drawAtPoint:NSMakePoint(w > 0 ? p.x + (w - ts.width) / 2 : p.x, p.y) withAttributes:a];
}

- (CGFloat)xForFreq:(double)f in:(NSRect)g { return g.origin.x + g.size.width * std::log(f / 20.0) / std::log(1000.0); }
- (double)freqForX:(CGFloat)x in:(NSRect)g { return 20.0 * std::pow(1000.0, std::fmin(std::fmax((x - g.origin.x) / g.size.width, 0.0), 1.0)); }
- (CGFloat)zeroY:(NSRect)g { return g.origin.y + g.size.height * 0.472; }   // the reduction scale read off the original's own axis (13.12.2026): zero line at 47 % of the height, 10 dB below it

- (void)drawRect:(NSRect)dirty {
    NSColor* bg = rgb(24, 30, 44), *panel = rgb(34, 42, 60), *ink = rgb(226, 232, 244), *dim = rgb(132, 146, 172), *accent = rgb(255, 176, 64), *fill = rgb(86, 120, 190, 0.55);
    [bg setFill]; NSRectFill(self.bounds);
    [panel setFill]; NSRectFill(NSMakeRect(0, 0, kLeft, kH));
    NSRectFill(NSMakeRect(kLeft, 0, kW - kLeft, kTop)); NSRectFill(NSMakeRect(kLeft, kH - kFoot, kW - kLeft, kFoot));
    [self text:@"resonance" at:NSMakePoint(0, 22) size:22 color:ink centeredIn:kLeft];
    [self text:@"Mantra" at:NSMakePoint(0, 52) size:10 color:dim centeredIn:kLeft];
    [self text:[NSString stringWithFormat:@"v%d", MR_VERSION] at:NSMakePoint(kW - 32, 11) size:10 color:dim centeredIn:0];   // the one version display: top right, next to linear phase, from the build's whole number
    [self text:[[NSString stringWithUTF8String:mr::kPresets[mPreset].name] stringByAppendingString:@"  ▾"] at:NSMakePoint(kLeft + 70, 9) size:12 color:ink centeredIn:0];
    for (int i = 0; i < 2; ++i) {
        NSRect r = NSMakeRect(kLeft + 250 + 26 * i, 7, 22, 20); [(i == mAB ? accent : rgb(52, 62, 86)) setFill]; [[NSBezierPath bezierPathWithRoundedRect:r xRadius:10 yRadius:10] fill];
        [self text:(i == 0 ? @"a" : @"b") at:NSMakePoint(r.origin.x, r.origin.y + 3) size:11 color:(i == mAB ? rgb(20, 20, 20) : ink) centeredIn:r.size.width];
    }
    { NSRect r = NSMakeRect(kLeft + 306, 7, 46, 20); [rgb(52, 62, 86) setFill]; [[NSBezierPath bezierPathWithRoundedRect:r xRadius:10 yRadius:10] fill];
      [self text:(mAB == 0 ? @"a > b" : @"b > a") at:NSMakePoint(r.origin.x, r.origin.y + 3) size:11 color:ink centeredIn:r.size.width]; }
    [self drawRT]; const BOOL rt = [self rtOn];
    if (mSideOpen) {
        [rgb(29, 36, 52) setFill]; NSRectFill(NSMakeRect(kLeft + 18, kTop, kSide, kH - kTop - kFoot));
    }
    [self text:(mSideOpen ? @"‹" : @"›") at:NSMakePoint(kLeft + 4, kTop + 6) size:14 color:dim centeredIn:0];

    NSRect g = [self graphRect]; CGFloat y0 = [self zeroY:g]; const double range = 10.0; CGFloat pxPerDb = (NSMaxY(g) - y0) / range;
    [rgb(18, 23, 34) setFill]; NSRectFill(g);
    static const double gf[8] = {100, 250, 500, 1000, 2000, 4000, 8000, 16000}; static NSString* const gl[8] = {@"100", @"250", @"500", @"1k", @"2k", @"4k", @"8k", @"16k"};
    for (int i = 0; i < 8; ++i) {
        CGFloat x = [self xForFreq:gf[i] in:g]; [rgb(48, 58, 80) setFill]; NSRectFill(NSMakeRect(x, g.origin.y, 1, g.size.height));
        [self text:gl[i] at:NSMakePoint(x - 20, g.origin.y - 15) size:10 color:dim centeredIn:40];
    }
    for (int d = 3; d <= 9; d += 3) {
        CGFloat y = y0 + d * pxPerDb; [rgb(40, 49, 68) setFill]; NSRectFill(NSMakeRect(g.origin.x, y, g.size.width, 1));
        [self text:[NSString stringWithFormat:@"-%d", d] at:NSMakePoint(NSMaxX(g) + 4, y - 7) size:10 color:dim centeredIn:0];
    }
    [NSGraphicsContext saveGraphicsState]; NSRectClip(g);
    if (mEngine) {
        NSBezierPath* p = [NSBezierPath bezierPath]; [p moveToPoint:NSMakePoint(g.origin.x, y0)];
        for (int i = 0; i < mr::kDisp; ++i) {
            float r = -std::min(mEngine->dispGR[0][i], mEngine->dispGR[1][i]); if (!(r >= 0.f)) r = 0.f;
            mHold[i] = r > mHold[i] ? r : mHold[i] * 0.85f + r * 0.15f;
            [p lineToPoint:NSMakePoint(g.origin.x + g.size.width * i / (mr::kDisp - 1.0), y0 + mHold[i] * pxPerDb)];
        }
        [p lineToPoint:NSMakePoint(NSMaxX(g), y0)]; [p closePath]; [fill setFill]; [p fill];
    }
    [rgb(120, 136, 170) setFill]; NSRectFill(NSMakeRect(g.origin.x, y0, g.size.width, 1));
    double mc = mr::valueOf(mr::pMaxCut, [self get:mr::pMaxCut]);
    if (mc >= 0 && mc < range) { [rgb(120, 126, 140, 0.25) setFill]; NSRectFill(NSMakeRect(g.origin.x, y0 + mc * pxPerDb, g.size.width, NSMaxY(g) - y0 - mc * pxPerDb)); }
    mr::Settings s; mr::makeSettings(s, [self](int id) { return [self get:id]; });
    {
        NSBezierPath* c = [NSBezierPath bezierPath]; CGFloat up = (y0 - g.origin.y) / 1.2;
        for (int i = 0; i < mr::kDisp; ++i) {
            double f = 20.0 * std::pow(1000.0, i / (mr::kDisp - 1.0)), m, pre; mr::depthCurve(s, f, m, pre);
            CGFloat y = y0 - (CGFloat)(m - 1.0) * up; if (m < 1.0) y = y0 + (CGFloat)(1.0 - m) * (NSMaxY(g) - y0);
            NSPoint pt = NSMakePoint(g.origin.x + g.size.width * i / (mr::kDisp - 1.0), y);
            if (i == 0) [c moveToPoint:pt]; else [c lineToPoint:pt];
        }
        [ink setStroke]; [c setLineWidth:1.6]; [c stroke];
    }
    for (int b = 0; b < mr::kBands; ++b) {
        if (!s.bands[b].used) continue;
        NSPoint c = [self nodePoint:b settings:s graph:g];
        NSRect r = NSMakeRect(c.x - 6, c.y - 6, 12, 12); NSBezierPath* o = [NSBezierPath bezierPathWithOvalInRect:r];
        NSColor* col = b == mSel ? accent : rgb(110, 190, 255);
        if (s.bands[b].enabled) { [col setFill]; [o fill]; } else { [bg setFill]; [o fill]; }
        [col setStroke]; [o setLineWidth:1.5]; [o stroke];
    }
    [NSGraphicsContext restoreGraphicsState];
    if (mSel < 0) [self text:@"double-click the graph to add a band  ·  drag a node  ·  scroll on a node for Q  ·  right-click for its shape" at:NSMakePoint(g.origin.x, NSMaxY(g) + 9) size:10 color:dim centeredIn:0];

    for (size_t i = 0; i < mCtls.size(); ++i) {
        const Ctl& c = mCtls[i]; double x = [self get:c.param]; NSString* txt = [NSString stringWithUTF8String:mr::textOf(c.param, x).c_str()];
        NSString* label = [NSString stringWithUTF8String:c.label];
        switch (c.type) {
            case cKnob: {
                NSPoint ctr = NSMakePoint(NSMidX(c.r), NSMidY(c.r)); CGFloat rad = c.r.size.width / 2;
                [self text:label at:NSMakePoint(c.r.origin.x - 20, c.r.origin.y - 18) size:11 color:dim centeredIn:c.r.size.width + 40];
                NSBezierPath* ring = [NSBezierPath bezierPath]; // flipped view: angles run clockwise on screen
                [ring appendBezierPathWithArcWithCenter:ctr radius:rad startAngle:135 endAngle:405]; [rgb(58, 70, 96) setStroke]; [ring setLineWidth:4]; [ring stroke];
                NSBezierPath* val = [NSBezierPath bezierPath];
                [val appendBezierPathWithArcWithCenter:ctr radius:rad startAngle:135 endAngle:135 + 270 * x]; [accent setStroke]; [val setLineWidth:4]; [val stroke];
                NSBezierPath* body = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(c.r, 7, 7)]; [rgb(52, 62, 86) setFill]; [body fill];
                double a = (135 + 270 * x) * M_PI / 180.0;
                NSBezierPath* tick = [NSBezierPath bezierPath]; [tick moveToPoint:NSMakePoint(ctr.x + std::cos(a) * rad * 0.35, ctr.y + std::sin(a) * rad * 0.35)];
                [tick lineToPoint:NSMakePoint(ctr.x + std::cos(a) * (rad - 9), ctr.y + std::sin(a) * (rad - 9))]; [ink setStroke]; [tick setLineWidth:2]; [tick stroke];
                NSRect vb = NSMakeRect(ctr.x - 24, NSMaxY(c.r) + 6, 48, 18); [rgb(18, 23, 34) setFill]; [[NSBezierPath bezierPathWithRoundedRect:vb xRadius:4 yRadius:4] fill];
                [self text:txt at:NSMakePoint(vb.origin.x, vb.origin.y + 2) size:11 color:ink centeredIn:vb.size.width];
                break;
            }
            case cBox: {
                BOOL side = c.r.origin.x < kLeft + 18 + kSide && c.r.origin.y > kTop && c.r.origin.y < kH - kFoot;
                if (label.length) [self text:label at:(side ? NSMakePoint(c.r.origin.x, c.r.origin.y - 14) : NSMakePoint(c.r.origin.x - 38, c.r.origin.y + 2)) size:10 color:dim centeredIn:0];
                [rgb(18, 23, 34) setFill]; [[NSBezierPath bezierPathWithRoundedRect:c.r xRadius:4 yRadius:4] fill];
                [self text:txt at:NSMakePoint(c.r.origin.x, c.r.origin.y + 3) size:11 color:ink centeredIn:c.r.size.width];
                break;
            }
            case cToggle: {
                BOOL on = x >= 0.5; if (c.param >= mr::pBand0 && (c.param - mr::pBand0) % mr::kBandFields == mr::bUsed) on = NO;
                const BOOL grey = rt && c.param == mr::pLinearPhase;      // RT holds it off
                [(on ? accent : grey ? rgb(40, 47, 66) : rgb(52, 62, 86)) setFill]; [[NSBezierPath bezierPathWithRoundedRect:c.r xRadius:10 yRadius:10] fill];
                [self text:label at:NSMakePoint(c.r.origin.x, c.r.origin.y + 3) size:11 color:(on ? rgb(20, 20, 20) : grey ? rgb(100, 110, 132) : ink) centeredIn:c.r.size.width];
                break;
            }
            case cChoice: {
                if (label.length) [self text:label at:NSMakePoint(c.r.origin.x - 48, c.r.origin.y + 3) size:10 color:dim centeredIn:0];
                [rgb(18, 23, 34) setFill]; [[NSBezierPath bezierPathWithRoundedRect:c.r xRadius:4 yRadius:4] fill];
                [self text:[txt stringByAppendingString:@"  ▾"] at:NSMakePoint(c.r.origin.x, c.r.origin.y + 3) size:11 color:ink centeredIn:c.r.size.width];
                break;
            }
            case cSwitch2: {
                [rgb(18, 23, 34) setFill]; [[NSBezierPath bezierPathWithRoundedRect:c.r xRadius:11 yRadius:11] fill];
                int v = (int)mr::valueOf(c.param, x); NSRect half = NSMakeRect(c.r.origin.x + (v ? c.r.size.width / 2 : 0), c.r.origin.y, c.r.size.width / 2, c.r.size.height);
                [accent setFill]; [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(half, 2, 2) xRadius:9 yRadius:9] fill];
                const char* const* nm = mr::choiceNames(c.param);
                [self text:[NSString stringWithUTF8String:nm[0]] at:NSMakePoint(c.r.origin.x, c.r.origin.y + 4) size:11 color:(v ? ink : rgb(20, 20, 20)) centeredIn:c.r.size.width / 2];
                [self text:[NSString stringWithUTF8String:nm[1]] at:NSMakePoint(NSMidX(c.r), c.r.origin.y + 4) size:11 color:(v ? rgb(20, 20, 20) : ink) centeredIn:c.r.size.width / 2];
                break;
            }
        }
    }
}

- (NSPoint)nodePoint:(int)b settings:(const mr::Settings&)s graph:(NSRect)g {
    CGFloat y0 = [self zeroY:g]; const mr::Band& B = s.bands[b];
    CGFloat y = y0 - (CGFloat)(B.depth / 10.0) * (y0 - g.origin.y - 8);
    if (B.depth < 0) y = y0 - (CGFloat)(B.depth / 10.0) * (NSMaxY(g) - y0 - 8);
    if (B.shape == mr::LowCut || B.shape == mr::HighCut || B.shape == mr::BandReject) y = y0;
    return NSMakePoint([self xForFreq:B.freq in:g], y);
}

- (int)nodeAt:(NSPoint)p {
    mr::Settings s; mr::makeSettings(s, [self](int id) { return [self get:id]; }); NSRect g = [self graphRect];
    for (int b = 0; b < mr::kBands; ++b) {
        if (!s.bands[b].used) continue;
        NSPoint c = [self nodePoint:b settings:s graph:g];
        if (std::fabs(c.x - p.x) < 9 && std::fabs(c.y - p.y) < 9) return b;
    }
    return -1;
}
- (int)ctlAt:(NSPoint)p { for (size_t i = 0; i < mCtls.size(); ++i) if (NSPointInRect(p, NSInsetRect(mCtls[i].r, -3, -3))) return (int)i; return -1; }

- (void)mouseDown:(NSEvent*)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil]; mLast = p; mDrag = -1; mNode = -1;
    if (NSPointInRect(p, NSMakeRect(kLeft, kTop, 18, 26))) { mSideOpen = !mSideOpen; [self layoutControls]; [self setNeedsDisplay:YES]; return; }
    if (NSPointInRect(p, NSMakeRect(kLeft + 69, 4, 173, 26))) { [self popPresets:e]; return; }
    for (int i = 0; i < 2; ++i) if (NSPointInRect(p, NSMakeRect(kLeft + 250 + 26 * i, 5, 24, 24))) { [self switchSlot:i]; return; }
    if (NSPointInRect(p, NSMakeRect(kLeft + 306, 5, 46, 24))) { mSlot[1 - mAB] = [self snapshot]; [self setNeedsDisplay:YES]; return; }
    if (NSPointInRect(p, [self rtRect])) { [self pressRT]; return; }
    int i = [self ctlAt:p];
    if (i >= 0) {
        Ctl c = mCtls[i]; double x = [self get:c.param];
        if ([self rtOn] && c.param == mr::pLinearPhase) return;
        if ([self rtOn] && c.param == mr::pLowLatency) { [self pressRT]; return; }   // ending low latency ends RT: linear phase comes back too
        if (c.type == cToggle) {
            if (c.param >= mr::pBand0 && (c.param - mr::pBand0) % mr::kBandFields == mr::bUsed) { [self set:c.param to:0]; [self set:c.param + 1 to:0]; mSel = -1; [self layoutControls]; return; }
            [self set:c.param to:(x >= 0.5 ? 0.0 : 1.0)]; return;
        }
        if (c.type == cSwitch2) { [self set:c.param to:(p.x > NSMidX(c.r) ? 1.0 : 0.0)]; return; }
        if (c.type == cChoice) { [self popChoice:c.param event:e]; return; }
        if (e.clickCount == 2) { [self set:c.param to:mr::defaultNorm(c.param)]; return; }
        mDrag = i; return;
    }
    NSRect g = [self graphRect];
    if (NSPointInRect(p, g)) {
        int b = [self nodeAt:p];
        if (b >= 0) {
            if (e.clickCount == 2) { int o = mr::pBand0 + b * mr::kBandFields + mr::bEnabled; [self set:o to:([self get:o] >= 0.5 ? 0.0 : 1.0)]; }
            mSel = b; mNode = b; [self layoutControls]; [self setNeedsDisplay:YES]; return;
        }
        if (e.clickCount == 2) {
            for (int nb = 0; nb < mr::kBands; ++nb) {
                int o = mr::pBand0 + nb * mr::kBandFields;
                if ([self get:o + mr::bUsed] >= 0.5) continue;
                double f = [self freqForX:p.x in:g]; int shape = f < 40 ? mr::LowCut : (f > 14000 ? mr::HighCut : mr::Bell);
                [self set:o + mr::bShape to:shape / 7.0]; [self set:o + mr::bFreq to:mr::normFromFreq(f)]; [self set:o + mr::bDepth to:0.5];
                [self set:o + mr::bQ to:mr::normOf(o + mr::bQ, 0.7)]; [self set:o + mr::bSlope to:0.5]; [self set:o + mr::bFocus to:0.5];
                [self set:o + mr::bUsed to:1]; [self set:o + mr::bEnabled to:1];
                mSel = nb; mNode = nb; [self layoutControls]; break;
            }
            return;
        }
        mSel = -1; [self layoutControls]; [self setNeedsDisplay:YES];
    }
}

- (void)mouseDragged:(NSEvent*)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    CGFloat fine = (e.modifierFlags & NSEventModifierFlagShift) ? 0.1 : 1.0;
    if (mDrag >= 0 && mDrag < (int)mCtls.size()) {
        const Ctl& c = mCtls[mDrag];
        [self set:c.param to:[self get:c.param] + (mLast.y - p.y) * fine / 200.0];
    } else if (mNode >= 0) {
        NSRect g = [self graphRect]; int o = mr::pBand0 + mNode * mr::kBandFields;
        [self set:o + mr::bFreq to:mr::normFromFreq([self freqForX:p.x in:g])];
        [self set:o + mr::bDepth to:[self get:o + mr::bDepth] + (mLast.y - p.y) * fine / (g.size.height * 0.8)];
    }
    mLast = p;
}
- (void)mouseUp:(NSEvent*)e { mDrag = -1; mNode = -1; }

- (void)scrollWheel:(NSEvent*)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil]; int b = [self nodeAt:p];
    if (b >= 0) { int o = mr::pBand0 + b * mr::kBandFields + mr::bQ; [self set:o to:[self get:o] + e.scrollingDeltaY * 0.004]; [self set:o + 1 to:[self get:o + 1] + e.scrollingDeltaY * 0.004]; return; }
    int i = [self ctlAt:p];
    if (i >= 0 && (mCtls[i].type == cKnob || mCtls[i].type == cBox)) [self set:mCtls[i].param to:[self get:mCtls[i].param] + e.scrollingDeltaY * 0.002];
}

- (void)rightMouseDown:(NSEvent*)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil]; int b = [self nodeAt:p];
    if (b >= 0) { mSel = b; [self layoutControls]; [self popChoice:mr::pBand0 + b * mr::kBandFields + mr::bShape event:e]; }
}

- (std::vector<float>)snapshot { std::vector<float> v(mr::kNumParams); for (int i = 0; i < mr::kNumParams; ++i) v[i] = (float)[self get:i]; return v; }
- (void)restore:(const std::vector<float>&)v { if ((int)v.size() != mr::kNumParams) return; for (int i = 0; i < mr::kNumParams; ++i) [self set:i to:v[i]]; mSel = -1; [self layoutControls]; }
- (void)switchSlot:(int)to {
    if (to == mAB) return;
    mSlot[mAB] = [self snapshot]; mAB = to;
    if (!mSlot[to].empty()) [self restore:mSlot[to]];
    [self setNeedsDisplay:YES];
}
- (void)popPresets:(NSEvent*)e {
    NSMenu* m = [[NSMenu alloc] initWithTitle:@""];
    for (int i = 0; i < mr::kNumPresets; ++i) {
        NSMenuItem* it = [[NSMenuItem alloc] initWithTitle:[NSString stringWithUTF8String:mr::kPresets[i].name] action:@selector(presetPicked:) keyEquivalent:@""];
        it.target = self; it.tag = i; it.state = (i == mPreset) ? NSControlStateValueOn : NSControlStateValueOff; [m addItem:it];
    }
    [NSMenu popUpContextMenu:m withEvent:e forView:self];
}
- (void)presetPicked:(NSMenuItem*)it {
    int pr = (int)it.tag; if (pr < 0 || pr >= mr::kNumPresets) return;
    for (int i = 0; i < mr::kNumParams; ++i) [self set:i to:mr::presetNorm(pr, i)];
    mPreset = pr; mSel = -1; [self layoutControls]; [self setNeedsDisplay:YES];
}

- (void)popChoice:(int)param event:(NSEvent*)e {
    NSMenu* m = [[NSMenu alloc] initWithTitle:@""]; int n = mr::choiceCount(param); const char* const* names = mr::choiceNames(param);
    int curv = (int)mr::valueOf(param, [self get:param]);
    for (int i = 0; i < n; ++i) {
        NSMenuItem* it = [[NSMenuItem alloc] initWithTitle:[NSString stringWithUTF8String:names[i]] action:@selector(choicePicked:) keyEquivalent:@""];
        it.target = self; it.tag = param * 16 + i; it.state = (i == curv) ? NSControlStateValueOn : NSControlStateValueOff; [m addItem:it];
    }
    [NSMenu popUpContextMenu:m withEvent:e forView:self];
}
- (void)choicePicked:(NSMenuItem*)it {
    int param = (int)(it.tag / 16), i = (int)(it.tag % 16);
    [self set:param to:(double)i / (mr::choiceCount(param) - 1)]; [self layoutControls];
}
@end

@interface MRFactory : NSObject <AUCocoaUIBase>
@end
@implementation MRFactory
- (unsigned)interfaceVersion { return 0; }
- (NSString*)description { return @"Mantra Resonance"; }
- (NSView*)uiViewForAudioUnit:(AudioUnit)au withSize:(NSSize)size { return [[MRView alloc] initWithAU:au]; }
@end
