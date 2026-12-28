#pragma once

// Interaction state and hit-testing types for the pedal board.

struct FxPedalInteraction
{
  int dragKnob = -1;
  int dragPedal = -1;
  int editKnob = -1;
  int editPedal = -1;
  float scrollX = 0.f;
  bool scrollDrag = false;
  float scrollDragOffsetX = 0.f;
};

enum class FxPedalHit
{
  None,
  Knob,
  KnobEdit,
  Footswitch,
  Remove,
  MoveLeft,
  MoveRight,
  AddFront,
  AddEnd,
  LoadIR,
  ReverbModePrev,
  ReverbModeNext
};

struct FxPedalHitResult
{
  FxPedalHit action = FxPedalHit::None;
  int pedal = -1;
  int index = -1;
};
