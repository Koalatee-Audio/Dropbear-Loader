#pragma once

/**
 * Block size and gain limits shared by the offline matching / auto-level
 * renders and the audio-thread reset path. Kept in one header so the matching
 * translation unit and the plugin core cannot drift apart.
 */
constexpr int kMatchBlockSize = 512;
constexpr double kMatchMaxGainDb = 30.0;
constexpr double kMatchSmoothSeconds = 0.03;
