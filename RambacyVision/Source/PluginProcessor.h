#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Analyzer.h"
#include "Loudness.h"

namespace rb
{
constexpr int kBands = 8, kAuto = 3;

struct StereoRing
{
    static constexpr int kSize = 1 << 17, kMask = kSize - 1;
    MonoRing l, r, pre;
};

struct AutoSlot { std::atomic<bool> on { false }; std::atomic<double> f { 100 }; double lastSeen = 0; };
}

class VisionProcessor : public juce::AudioProcessor, private juce::TimeSliceClient
{
public:
    VisionProcessor();
    ~VisionProcessor() override;

    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    juce::AudioProcessorValueTreeState apvts;

    rb::eq::BandP bandParams (int i) const;
    rb::eq::WidthP widthParams() const;
    double autoDepth() const { return autoOn->load() > 0.5f ? -(double) autoDepthP->load() : 0.0; }
    double fs() const { return sr.load(); }

    // key source: 0 = every other track, 1 = sidechain input, otherwise the uid of one instance
    std::atomic<juce::uint64> keyUid { 0 };
    juce::uint64 myUid() const { return slot != nullptr ? slot->uid.load() : 0; }
    int fixConflicts();                                            // writes ducking EQ bands at the detected conflicts, returns how many

    // meters
    std::atomic<double> vu[2] { 0.0, 0.0 };
    std::atomic<float> mom { -80 }, sht { -80 }, integ { -80 }, lra { 0 }, tpMax { 0 }, correlation { 1 }, rmsL { 0 }, rmsR { 0 }, peakL { 0 }, peakR { 0 }, balance { 0 };
    std::atomic<bool> resetMeters { false }, scPresent { false };
    std::atomic<float> bandDuck[rb::kBands] {}, autoDuck[rb::kAuto] {};
    rb::AutoSlot autos[rb::kAuto];
    rb::StereoRing ring;

    // the floating monitor strip belongs to the plugin, not to its window: it stays when the window is closed
    void showStrip (bool);
    bool stripOpen() const { return strip != nullptr; }
    juce::Component* stripComponent() const { return strip.get(); }

    std::atomic<int> editors { 0 };
    rb::Frame frame() const { const juce::ScopedLock sl (frameLock); return shared; }
    void refineBands();                                            // high-precision filter fit, off the audio thread
    void analyse (double dt);                                      // one analysis step (called by the worker; public for the tests)

private:
    int useTimeSlice() override;
    void processChunk (float* L, float* R, const float* scL, const float* scR, int n) noexcept;
    void fillKey (int n, const float* scL, const float* scR) noexcept;

    struct Worker : juce::TimeSliceThread { Worker() : TimeSliceThread ("Rambacy analysis") { startThread(); } ~Worker() override { stopThread (2000); } };
    juce::SharedResourcePointer<Worker> worker;

    rb::Slot* slot = nullptr;
    std::atomic<double> sr { 48000 };
    struct BandPtrs { std::atomic<float>*on, *type, *f, *g, *q, *slope, *chan, *duck; } bp[rb::kBands];
    std::atomic<float>*eqOn, *inG, *outG, *mon, *vuRef, *vuMode, *autoOn, *autoDepthP, *autoRel, *wl, *wm, *wh, *monoB, *x1, *x2, *roleP, *speedP;

    static constexpr int kChunk = 512;
    rb::eq::Band band[rb::kBands], autoBand[rb::kAuto];
    rb::eq::Width width;
    juce::SpinLock fineLock; rb::eq::Refined fineShared[rb::kBands], fineAudio[rb::kBands]; std::atomic<int> fineSeq { 0 }; int fineSeen = 0; rb::eq::BandP lastFit[rb::kBands]; double lastFitFs = 0;
    double gIn = 1, gOut = 1, dl[kChunk], dr[kChunk];
    float own[kChunk], key[kChunk], mono[kChunk], tmp[kChunk];
    double m00 = 1, m01 = 0, m10 = 0, m11 = 1;
    rb::meter::LoudnessMeter loud; rb::meter::Vu vuM[2];
    double cLL = 0, cRR = 0, cLR = 0, rl = 0, rr = 0; float pkL = 0, pkR = 0;
    struct Seen { juce::int64 pos = -1; int stale = 99; } seen[rb::Hub::kSlots];

    // ---- analysis thread ----
    void prepareAnalysis (double);
    void conflictPass (rb::Frame&, double dt, bool full);
    std::unique_ptr<rb::DualFFT> fA, fB, fC, fS;                    // long / mid / short for the display, fS for conflicts
    double anFs = 0, lastT = 0;
    std::vector<float> bufA, bufB;
    std::array<double, rb::kStrip> sLL {}, sRR {}, sLR {};
    std::array<float, rb::kPts> holdAge {};
    struct SlotState { juce::int64 pos = -1; double still = 0; std::array<float, rb::kConfBands> db {}, dbPre {}; float mx = -100, mxPre = -100; bool live = false; };
    std::map<juce::uint64, SlotState> ss;
    struct PairState { std::array<float, rb::kConfBands> before {}, after {}; std::map<int, double> refined; double seen = 0; };
    std::map<std::pair<juce::uint64, juce::uint64>, PairState> ps;
    double clock = 0;
    juce::CriticalSection frameLock; rb::Frame work, shared;
    juce::CriticalSection anLock;

    std::unique_ptr<juce::Component> strip;

    JUCE_DECLARE_WEAK_REFERENCEABLE (VisionProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VisionProcessor)
};
