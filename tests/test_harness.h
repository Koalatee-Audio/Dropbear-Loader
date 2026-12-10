#pragma once

// Shared test harness: failure reporting, CHECK macros and small signal helpers.

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include "IPlugConstants.h"

inline int gFailures = 0;

inline void ReportFailure(const char* file, int line, const std::string& expression)
{
  std::cerr << file << ":" << line << ": " << expression << '\n';
  ++gFailures;
}

#define CHECK(expr)                                                                                    \
  do                                                                                                   \
  {                                                                                                    \
    if (!(expr))                                                                                       \
      ReportFailure(__FILE__, __LINE__, #expr);                                                        \
  } while (false)

#define CHECK_CLOSE(actual, expected, tolerance)                                                       \
  do                                                                                                   \
  {                                                                                                    \
    const double actualValue = static_cast<double>(actual);                                            \
    const double expectedValue = static_cast<double>(expected);                                        \
    const double toleranceValue = static_cast<double>(tolerance);                                      \
    if (std::abs(actualValue - expectedValue) > toleranceValue)                                        \
    {                                                                                                  \
      ReportFailure(__FILE__, __LINE__,                                                                \
                    std::string(#actual) + " (" + std::to_string(actualValue) + ") != " + #expected + \
                      " (" + std::to_string(expectedValue) + ") +/- " + std::to_string(toleranceValue)); \
    }                                                                                                  \
  } while (false)

inline double Rms(const std::vector<iplug::sample>& values, int from, int to)
{
  double sum = 0.0;
  for (int i = from; i < to; i++)
  {
    const double value = static_cast<double>(values[static_cast<size_t>(i)]);
    sum += value * value;
  }

  return std::sqrt(sum / static_cast<double>(to - from));
}
