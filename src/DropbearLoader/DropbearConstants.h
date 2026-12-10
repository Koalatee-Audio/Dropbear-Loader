#pragma once

/**
 * Fixed topology counts shared by the plugin shell and the grouped state
 * headers it inherits. Kept outside the class so the state structs can size
 * their arrays without depending on DropbearLoader.
 */
namespace Dropbear
{
constexpr int kNumBands = 3;
constexpr int kNumPaths = 3;
constexpr int kNumIRSlots = 2;
// The third IR path is the final reverb slot, kept in the same state array.
constexpr int kReverbIRSlot = 2;
constexpr int kNumIRFiles = 3;
// Auto-level slots: bands 0-2, shared IR, reverb, main output, FX chain out.
constexpr int kNumAutoLevelSlots = 7;
constexpr int kAutoSlotIROut = 3;
constexpr int kAutoSlotReverbOut = 4;
constexpr int kAutoSlotMasterOut = 5;
constexpr int kAutoSlotChainOut = 6;
} // namespace Dropbear
