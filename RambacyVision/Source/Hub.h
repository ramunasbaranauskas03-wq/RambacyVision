#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <memory>
#include <array>

// =====================================================================================
// Rambacy Link — every Vision instance in the session publishes its output here, so each one
// can "hear" the others without any routing. Lock-free on the audio thread.
// =====================================================================================
namespace rb
{
static const juce::StringArray kRoles { "Track", "Kick", "Bass", "Sub", "Snare/Clap", "Hats", "Percussion", "Drum Bus", "Lead", "Pluck", "Pad/Chords", "Arp", "Vocal", "FX", "Reference", "Master" };
constexpr int kRoleMaster = 15, kRoleReference = 14;

struct MonoRing
{
    static constexpr int kSize = 1 << 17, kMask = kSize - 1;
    std::unique_ptr<std::atomic<float>[]> d { new std::atomic<float>[(size_t) kSize] };
    std::atomic<juce::int64> written { 0 };
    MonoRing() { for (int i = 0; i < kSize; ++i) d[(size_t) i].store (0.0f, std::memory_order_relaxed); }
    void write (const float* x, int n) noexcept
    {
        const auto w = written.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) d[(size_t) ((w + i) & kMask)].store (x[i], std::memory_order_relaxed);
        written.store (w + n, std::memory_order_release);
    }
    // newest n samples that end at absolute position 'end'
    void read (float* out, int n, juce::int64 end) const noexcept
    {
        for (int i = 0; i < n; ++i) { const auto p = end - n + i; out[i] = p < 0 ? 0.0f : d[(size_t) (p & kMask)].load (std::memory_order_relaxed); }
    }
};

struct Slot
{
    std::atomic<bool> used { false };
    std::atomic<juce::uint64> uid { 0 };
    std::atomic<int> role { 0 };
    std::atomic<MonoRing*> ring { nullptr };
};

class Hub
{
public:
    static constexpr int kSlots = 64;
    static Hub& get() { static Hub h; return h; }

    Slot* acquire (juce::uint64 uid)
    {
        const juce::ScopedLock sl (lock);
        for (size_t i = 0; i < slots.size(); ++i)
            if (! slots[i].used.load())
            {
                if (store[i] == nullptr) store[i] = std::make_unique<MonoRing>();       // kept for the life of the process: readers never see it vanish
                slots[i].uid = uid; slots[i].role = 0; slots[i].ring = store[i].get(); slots[i].used = true;
                return &slots[i];
            }
        return nullptr;
    }
    void release (Slot* s) { const juce::ScopedLock sl (lock); if (s != nullptr) { s->used = false; s->uid = 0; } }
    bool taken (juce::uint64 uid, const Slot* except) const { for (auto& s : slots) if (&s != except && s.used.load() && s.uid.load() == uid) return true; return false; }

    // "Kick", or "Kick 2" when several instances share a role
    juce::String nameOf (const Slot& s) const
    {
        const int r = s.role.load(); int k = 0, total = 0;
        for (auto& o : slots) if (o.used.load() && o.role.load() == r) { ++total; if (&o == &s) k = total; }
        auto nm = kRoles[r];
        return total > 1 || r == 0 ? nm + " " + juce::String (k) : nm;
    }
    std::array<Slot, kSlots> slots;
private:
    juce::CriticalSection lock;
    std::array<std::unique_ptr<MonoRing>, kSlots> store;
};
}
