#include <cstdlib>
#include <iostream>
#include <string_view>

#include "config.h"
#include "test_harness.h"
#include "test_registry.h"

static_assert(std::string_view(PLUG_CHANNEL_IO) == "1-1 2-2",
              "The host I/O must stay stereo at most");
static_assert(APP_NUM_CHANNELS == 2, "The standalone app must stay stereo at most");

int main()
{
  RunDspTests();
  RunPresetTests();
  RunStateTests();
  RunLibraryTests();

  if (gFailures > 0)
  {
    std::cerr << gFailures << " check(s) failed\n";
    return EXIT_FAILURE;
  }

  std::cout << "All checks passed\n";
  return EXIT_SUCCESS;
}

