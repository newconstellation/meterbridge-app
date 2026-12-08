#pragma once

// Meter Bridge local addition (send upstream to Prism): frequency zoom for
// spectrum views. Full shows 20 Hz to 20 kHz; Low, Mid and Hi zoom into one
// part of the range. Low / Mid / Hi overlap a little on purpose, so a sound
// that sits on a boundary is never cut in half.

#include <juce_core/juce_core.h>

#include <array>
#include <cmath>
#include <vector>

namespace FrequencyZoom
{
    enum class Zoom { full, low, mid, hi };

    inline constexpr std::array<Zoom, 4> all { Zoom::full, Zoom::low, Zoom::mid, Zoom::hi };

    struct Range
    {
        float lowHz, highHz;

        float hzAt (float norm) const noexcept   { return lowHz * std::pow (highHz / lowHz, norm); }
        float normAt (float hz) const noexcept   { return std::log (hz / lowHz) / std::log (highHz / lowHz); }
    };

    inline Range range (Zoom z) noexcept
    {
        switch (z)
        {
            case Zoom::low:  return { 20.0f, 400.0f };
            case Zoom::mid:  return { 400.0f, 4000.0f };
            case Zoom::hi:   return { 3000.0f, 20000.0f };
            case Zoom::full: break;
        }
        return { 20.0f, 20000.0f };
    }

    inline juce::String id (Zoom z)
    {
        switch (z)
        {
            case Zoom::low:  return "low";
            case Zoom::mid:  return "mid";
            case Zoom::hi:   return "hi";
            case Zoom::full: break;
        }
        return "full";
    }

    inline Zoom fromId (const juce::String& s)
    {
        for (auto z : all)
            if (id (z) == s)
                return z;
        return Zoom::full;
    }

    /// "Low", "Mid"...
    inline juce::String name (Zoom z)
    {
        switch (z)
        {
            case Zoom::low:  return "Low";
            case Zoom::mid:  return "Mid";
            case Zoom::hi:   return "Hi";
            case Zoom::full: break;
        }
        return "Full";
    }

    /// A frequency as a short axis label: 30, 150, 1k, 1.5k, 12k.
    inline juce::String label (float hz)
    {
        if (hz < 1000.0f)
            return juce::String (juce::roundToInt (hz));
        const float k = hz / 1000.0f;
        return (std::abs (k - std::round (k)) < 0.01f ? juce::String (juce::roundToInt (k)) : juce::String (k, 1)) + "k";
    }

    /// The range as text for menus and titles, e.g. "20 - 400 Hz".
    inline juce::String rangeText (Zoom z)
    {
        const auto dash = juce::String::fromUTF8 ("\xe2\x80\x93");
        switch (z)
        {
            case Zoom::low:  return "20" + dash + "400 Hz";
            case Zoom::mid:  return "400 Hz" + dash + "4 kHz";
            case Zoom::hi:   return "3" + dash + "20 kHz";
            case Zoom::full: break;
        }
        return "20 Hz" + dash + "20 kHz";
    }

    /// Grid lines and labels for each zoom, spaced so the labels stay readable.
    inline const std::vector<float>& marks (Zoom z)
    {
        static const std::vector<float> full { 30, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
        static const std::vector<float> low  { 20, 30, 40, 50, 60, 80, 100, 150, 200, 300, 400 };
        static const std::vector<float> mid  { 400, 500, 600, 800, 1000, 1500, 2000, 3000, 4000 };
        static const std::vector<float> hi   { 3000, 4000, 5000, 6000, 8000, 10000, 12000, 15000, 20000 };
        switch (z)
        {
            case Zoom::low:  return low;
            case Zoom::mid:  return mid;
            case Zoom::hi:   return hi;
            case Zoom::full: break;
        }
        return full;
    }

    /// FFT size (as a power of two) for a zoom: Low uses a longer FFT so the
    /// bottom octaves get finer frequency detail.
    inline int fftOrder (Zoom z, int normalOrder) noexcept { return z == Zoom::low ? normalOrder + 1 : normalOrder; }

    /// Where to put a label centred on x so it stays inside [left, right].
    inline float clampLabelCentre (float x, float halfWidth, float left, float right) noexcept
    {
        return juce::jlimit (left + halfWidth, right - halfWidth, x);
    }
}
