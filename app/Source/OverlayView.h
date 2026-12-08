#pragma once

#include "MeterHub.h"

#include <prism/SpectrumAnalyzer.h>
#include "ui/FrequencyZoom.h"

#include <array>
#include <vector>

/// Up to six sources' spectra as coloured traces on one graph, with the sum
/// of the shown sources over time as a background, and an inputs sidebar
/// (pick, show / solo, line thickness, integrated loudness, momentary bar).
///
/// Each overlay keeps its own inputs (slots A to F), background, averaging,
/// peak hold, range and line thicknesses, so two windows can watch different
/// sets of sources.
///
/// Background styles:
/// - split:     traces on a clean graph, the summed waterfall underneath it
///              (newest row at the top, time running down).
/// - quietBlue: the summed waterfall behind the traces in one dim blue hue.
/// - grey3d:    the sum as a grey 3D surface behind the traces (loud ridges warm
///              into heat colours), newest slice
///              at the front, older slices stepping back and fading into the
///              dark, with the live sum drawn as a bright ivory "now" line.
///
/// Traces can glow: a soft halo around each line and a fill in the source's
/// colour that fades downward under it. Hovering the graph shows a crosshair
/// with a large Hz / dB readout and each shown input's level at that Hz.
///
/// Zoom: Full (20 Hz - 20 kHz), Low (20 - 400 Hz), Mid (400 Hz - 4 kHz) or
/// Hi (3 - 20 kHz). Traces, background history and Hz marks all follow it.
class OverlayView final : public juce::Component
{
public:
    enum class Style { split, quietBlue, grey3d };

    OverlayView();

    void update (MeterHub&);

    void setStyle (Style);
    Style getStyle() const noexcept { return style; }
    static juce::String styleId (Style);
    static Style styleFromId (const juce::String&);

    /// Spectrum averaging (response time) choices, in seconds.
    static constexpr std::array<float, 5> averagingChoices { 0.0f, 0.1f, 0.3f, 1.0f, 3.0f };
    void setAveragingIndex (int index);
    int getAveragingIndex() const noexcept { return averagingIndex; }

    /// Peak hold time choices in seconds: index 0 = off, negative = infinite (click to clear).
    static constexpr std::array<float, 6> peakChoices { 0.0f, 0.5f, 1.0f, 3.0f, 10.0f, -1.0f };
    void setPeakIndex (int index);
    int getPeakIndex() const noexcept { return peakIndex; }

    /// Range choices: the bottom of the scale in dBFS (the top is 0 dBFS).
    static constexpr std::array<float, 3> rangeChoices { -60.0f, -84.0f, -96.0f };
    void setRangeIndex (int index);
    int getRangeIndex() const noexcept { return rangeIndex; }

    /// Frequency zoom: Full, Low, Mid or Hi. Changing it starts the background history afresh.
    using Zoom = FrequencyZoom::Zoom;
    void setZoom (Zoom);
    Zoom getZoom() const noexcept { return zoom; }

    /// Line thickness choices for a slot's trace, in pixels.
    static constexpr std::array<float, 4> thicknessChoices { 1.2f, 2.2f, 3.5f, 5.0f };
    void setThickness (int slot, int index);

    /// Puts a library source (or nothing, with an empty id) in slot A-F of this overlay.
    void setSlot (int slot, const juce::String& sourceId);

    /// Bit i set = source i shown.
    int getShownMask() const noexcept;
    void setShownMask (int mask);

    /// Writes / reads every overlay setting as properties of a window's state.
    /// Missing inputs fall back to the engine's defaults (the last set picked).
    void saveTo (juce::ValueTree& state) const;
    void restoreFrom (const juce::ValueTree& state, AudioEngine&);

    void clearPeaks();

    /// Soft glow and fading fill under each trace (on by default).
    void setGlow (bool);
    bool getGlow() const noexcept { return glow; }

    /// Shows the hover readout at a point, as if the mouse were there (snapshots).
    void showReadoutAt (juce::Point<float> position);
    void hideReadout();

    std::function<void()> onSettingsChanged;

    void resetDisplay();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override { resetDisplay(); }
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

private:
    static constexpr int fftOrder = 13;   // 8192 points
    static constexpr int hopSize = 2048;
    static constexpr int tracePoints = 240;
    static constexpr int historyCols = 360;
    static constexpr int historyRows = 160;
    static constexpr float topDb = 0.0f;
    float bottomDb() const noexcept { return rangeChoices[(size_t) rangeIndex]; }

    // Fixed level scale for every background, so history never changes once
    // drawn. The floors follow the chosen range (defaults: -72 and -60 dBFS).
    static constexpr float heatTopDb = -12.0f;
    float heatFloorDb() const noexcept { return bottomDb() + 12.0f; }
    float floor3dDb() const noexcept { return bottomDb() + 24.0f; }

    // 3D: each slice is the loudest of a few history rows, frozen once committed.
    static constexpr int slices3d = 40;
    static constexpr int rowsPerSlice = 3;
    static constexpr int sliceCols = historyCols / 2;

    /// One side (L or R) of a slot's analysis.
    struct Side
    {
        prism::SpectrumAnalyzer analyzer;
        std::vector<float> ring, frame;
        int ringWrite = 0, samplesSinceFrame = 0;
    };

    /// A slot's spectrum. A stereo source keeps L and R apart and averages
    /// their power per frequency, so out-of-phase content never cancels.
    struct Channel
    {
        std::array<Side, 2> sides;
        bool stereo = true;
        std::array<float, tracePoints> trace {}, peak {}, peakAge {};
        double lastPeakUpdate = 0.0;
    };

    void prepare (double sampleRate);
    bool pushSamples (Side&, const float* samples, int n);   // true when a new frame was analysed
    float sideLevel (const Side&, float hzLo, float hzHi, bool peak) const noexcept;
    float bandLevel (const Channel&, float hzLo, float hzHi, bool peak) const noexcept;
    void showSlotMenu (int slot);
    void showThicknessMenu (int slot);
    void settingsChanged();
    void updatePeaks (Channel&, const std::array<float, tracePoints>& framePeak, double now);
    bool isVisible (int source) const noexcept;
    void addHistoryRow();
    void commitRowTo3d (const float* row);
    void applyAveraging();
    void rebuildWaterfallImage();

    juce::Rectangle<float> plotArea (juce::Rectangle<float> face, bool withHzLabels) const;
    void drawAxes (juce::Graphics&, juce::Rectangle<float> face, juce::Rectangle<float> plot, bool hzLabels) const;
    void drawTraces (juce::Graphics&, juce::Rectangle<float> plot) const;
    void drawGrey3d (juce::Graphics&, juce::Rectangle<float> plot) const;
    void drawReadout (juce::Graphics&) const;
    void setHover (juce::Point<float> position);
    float traceLevelAt (int source, float norm) const noexcept;
    void drawSidebar (juce::Graphics&, juce::Rectangle<float> area);

    float freqAt (float norm) const noexcept;   // 0..1 -> the zoom's range, log
    float normAt (float hz) const noexcept;

    Style style = Style::grey3d;
    Zoom zoom = Zoom::full;
    FrequencyZoom::Range zoomRange = FrequencyZoom::range (Zoom::full);
    double sampleRate = 48000.0;
    std::array<Channel, Sources::count> channels;
    std::array<juce::String, Sources::count> slotIds;
    std::array<int, Sources::count> thickness {};
    std::array<bool, Sources::count> shown {};
    std::array<bool, Sources::count> enabled {};
    std::array<juce::String, Sources::count> names;
    std::array<juce::Colour, Sources::count> colours;
    AudioEngine* engine = nullptr;
    std::array<float, Sources::count> integrated {}, momentary {};
    int solo = -1;

    std::vector<float> history = std::vector<float> ((size_t) (historyCols * historyRows), -150.0f);
    int historyNewest = 0;   // row index of the newest line
    std::vector<float> slices = std::vector<float> ((size_t) (slices3d * sliceCols), -150.0f);
    std::array<float, sliceCols> pendingSlice {};
    int pendingRows = 0;
    int sliceNewest = 0;
    int averagingIndex = 2;
    int peakIndex = 2;
    int rangeIndex = 1;
    juce::Image waterfall { juce::Image::RGB, historyCols, historyRows, true };

    // Glow fill: one column per trace point, drawn stretched over the plot.
    static constexpr int glowRows = 200;
    juce::Image glowImage { juce::Image::ARGB, tracePoints, glowRows, true };
    void rebuildGlowImage (int numShown);

    juce::TextButton styleButton, averagingButton, peakButton, rangeButton, zoomButton;
    juce::Rectangle<float> plotBounds, waterfallBounds;
    bool glow = true;
    bool hovering = false;
    juce::Point<float> hoverPos;
    juce::Rectangle<float> mainPanel, sidePanel;
    std::array<juce::Rectangle<float>, Sources::count> eyeRects, soloRects, nameRects, thickRects;
};
