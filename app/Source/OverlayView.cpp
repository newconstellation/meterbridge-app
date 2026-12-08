#include "OverlayView.h"

#include "ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float sidebarGap = 8.0f;

    float dbToPower (float db) noexcept { return std::pow (10.0f, db * 0.1f); }
}

float OverlayView::freqAt (float norm) const noexcept { return zoomRange.hzAt (norm); }
float OverlayView::normAt (float hz) const noexcept { return zoomRange.normAt (hz); }

juce::String OverlayView::styleId (Style s)
{
    switch (s)
    {
        case Style::split:     return "split";
        case Style::quietBlue: return "quietBlue";
        case Style::grey3d:    return "grey3d";
    }
    return "split";
}

OverlayView::Style OverlayView::styleFromId (const juce::String& id)
{
    if (id == "quietBlue") return Style::quietBlue;
    if (id == "split")     return Style::split;
    return Style::grey3d;
}

OverlayView::OverlayView()
{
    prepare (48000.0);

    styleButton.setTooltip ("Background: Split, Quiet blue or 3D, and the glow under the traces");
    styleButton.setColour (juce::TextButton::buttonColourId, Theme::face);
    styleButton.setColour (juce::TextButton::textColourOffId, Theme::spectrumAccent);
    styleButton.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.addItem ("Split: traces above, sum waterfall below", true, style == Style::split, [this] { setStyle (Style::split); });
        menu.addItem ("Quiet blue: sum waterfall behind the traces", true, style == Style::quietBlue, [this] { setStyle (Style::quietBlue); });
        menu.addItem ("3D: sum as a grey 3D surface, heat colour on loud ridges", true, style == Style::grey3d, [this] { setStyle (Style::grey3d); });
        menu.addSeparator();
        menu.addItem ("Glow under traces", true, glow, [this] { setGlow (! glow); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (styleButton));
    };
    addAndMakeVisible (styleButton);

    averagingButton.setTooltip ("Spectrum averaging: how quickly the traces and background follow the music");
    averagingButton.setColour (juce::TextButton::buttonColourId, Theme::face);
    averagingButton.setColour (juce::TextButton::textColourOffId, Theme::spectrumAccent);
    averagingButton.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Averaging (response time)");
        const char* labels[] { "Off (instant)", "Fast  0.1 s", "Medium  0.3 s", "Slow  1 s", "Very slow  3 s" };
        for (int i = 0; i < (int) averagingChoices.size(); ++i)
            menu.addItem (labels[i], true, i == averagingIndex, [this, i] { setAveragingIndex (i); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (averagingButton));
    };
    addAndMakeVisible (averagingButton);

    peakButton.setTooltip ("Peak hold: how long the dashed peak lines hold before they fall. Click the spectrum to clear them.");
    peakButton.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Peak hold");
        const char* labels[] { "Off", "0.5 s", "1 s", "3 s", "10 s", "Infinite (click the spectrum to clear)" };
        for (int i = 0; i < (int) peakChoices.size(); ++i)
            menu.addItem (labels[i], true, i == peakIndex, [this, i] { setPeakIndex (i); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (peakButton));
    };

    rangeButton.setTooltip ("Range: the fixed bottom of the level scale. The traces, heat map and 3D history all use it.");
    rangeButton.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Range (fixed scale)");
        for (int i = 0; i < (int) rangeChoices.size(); ++i)
            menu.addItem (juce::String::fromUTF8 ("0 to \xe2\x88\x92") + juce::String ((int) -rangeChoices[(size_t) i]) + " dBFS",
                          true, i == rangeIndex, [this, i] { setRangeIndex (i); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (rangeButton));
    };

    zoomButton.setTooltip ("Zoom: the whole range, or Low (20-400 Hz), Mid (400 Hz-4 kHz) or Hi (3-20 kHz)");
    zoomButton.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Zoom");
        for (auto z : FrequencyZoom::all)
            menu.addItem (FrequencyZoom::name (z) + "   " + FrequencyZoom::rangeText (z), true, z == zoom, [this, z] { setZoom (z); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (zoomButton));
    };

    for (auto* b : { &peakButton, &rangeButton, &zoomButton })
    {
        b->setColour (juce::TextButton::buttonColourId, Theme::face);
        b->setColour (juce::TextButton::textColourOffId, Theme::spectrumAccent);
        addAndMakeVisible (*b);
    }

    shown.fill (true);
    thickness.fill (1);
    setStyle (Style::grey3d);
    setAveragingIndex (2);
    setPeakIndex (2);
    setRangeIndex (1);
    setZoom (Zoom::full);
}

void OverlayView::setZoom (Zoom z)
{
    const bool changed = z != zoom;
    const bool newFft = FrequencyZoom::fftOrder (z, fftOrder) != FrequencyZoom::fftOrder (zoom, fftOrder);
    zoom = z;
    zoomRange = FrequencyZoom::range (z);
    zoomButton.setButtonText ((z == Zoom::full ? juce::String ("Zoom: Full") : "Zoom: " + FrequencyZoom::name (z) + "  " + FrequencyZoom::rangeText (z))
                              + juce::String::fromUTF8 (" \xe2\x96\xbe"));
    if (changed)
    {
        // History drawn for the old range means nothing at the new one.
        if (newFft)
            prepare (sampleRate);
        resetDisplay();
    }
    settingsChanged();
}

void OverlayView::settingsChanged()
{
    if (onSettingsChanged)
        onSettingsChanged();
}

void OverlayView::setPeakIndex (int index)
{
    peakIndex = juce::jlimit (0, (int) peakChoices.size() - 1, index);
    const float seconds = peakChoices[(size_t) peakIndex];
    juce::String text = peakIndex == 0 ? juce::String ("Peak: off")
                      : seconds < 0.0f  ? juce::String ("Peak: hold")
                                        : "Peak: " + juce::String (seconds, seconds < 1.0f ? 1 : 0) + " s";
    peakButton.setButtonText (text + juce::String::fromUTF8 (" \xe2\x96\xbe"));
    clearPeaks();
    settingsChanged();
}

void OverlayView::setRangeIndex (int index)
{
    rangeIndex = juce::jlimit (0, (int) rangeChoices.size() - 1, index);
    rangeButton.setButtonText (juce::String::fromUTF8 ("Range: \xe2\x88\x92") + juce::String ((int) -bottomDb())
                               + juce::String::fromUTF8 (" dB \xe2\x96\xbe"));
    rebuildWaterfallImage();
    repaint();
    settingsChanged();
}

void OverlayView::setThickness (int slot, int index)
{
    if (slot < 0 || slot >= Sources::count)
        return;
    thickness[(size_t) slot] = juce::jlimit (0, (int) thicknessChoices.size() - 1, index);
    repaint();
    settingsChanged();
}

void OverlayView::setSlot (int slot, const juce::String& sourceId)
{
    if (slot < 0 || slot >= Sources::count || slotIds[(size_t) slot] == sourceId)
        return;
    slotIds[(size_t) slot] = sourceId;
    auto& c = channels[(size_t) slot];
    for (auto& side : c.sides)
        side.analyzer.reset();
    c.trace.fill (-150.0f);
    c.peak.fill (-150.0f);
    if (engine != nullptr)
        engine->setSlot (slot, sourceId);   // new overlay windows start from the last set picked
    repaint();
    settingsChanged();
}

void OverlayView::clearPeaks()
{
    for (auto& c : channels)
    {
        c.peak = c.trace;
        c.peakAge.fill (0.0f);
    }
    repaint();
}

void OverlayView::setGlow (bool on)
{
    glow = on;
    repaint();
    settingsChanged();
}

void OverlayView::saveTo (juce::ValueTree& state) const
{
    state.setProperty ("overlayGlow", glow, nullptr);
    state.setProperty ("overlayStyle", styleId (style), nullptr);
    state.setProperty ("overlayShown", getShownMask(), nullptr);
    state.setProperty ("overlayAveraging", averagingIndex, nullptr);
    state.setProperty ("overlayPeak", peakIndex, nullptr);
    state.setProperty ("overlayRange", rangeIndex, nullptr);
    state.setProperty ("overlayZoom", FrequencyZoom::id (zoom), nullptr);

    juce::StringArray ids, widths;
    for (int i = 0; i < Sources::count; ++i)
    {
        ids.add (slotIds[(size_t) i]);
        widths.add (juce::String (thickness[(size_t) i]));
    }
    state.setProperty ("overlaySlots", ids.joinIntoString (","), nullptr);
    state.setProperty ("overlayThickness", widths.joinIntoString (","), nullptr);
}

void OverlayView::restoreFrom (const juce::ValueTree& state, AudioEngine& e)
{
    engine = &e;
    setStyle (styleFromId (state.getProperty ("overlayStyle", "grey3d").toString()));
    int mask = state.getProperty ("overlayShown", (1 << Sources::count) - 1);
    if (! state.hasProperty ("overlaySlots"))
        mask |= 0x30;   // saved before slots E and F existed
    setShownMask (mask);
    setAveragingIndex (state.getProperty ("overlayAveraging", 2));
    setPeakIndex (state.getProperty ("overlayPeak", 2));
    setRangeIndex (state.getProperty ("overlayRange", 1));
    setGlow (state.getProperty ("overlayGlow", true));
    setZoom (FrequencyZoom::fromId (state.getProperty ("overlayZoom", "full").toString()));

    const auto ids = juce::StringArray::fromTokens (state.getProperty ("overlaySlots").toString(), ",", {});
    const auto widths = juce::StringArray::fromTokens (state.getProperty ("overlayThickness").toString(), ",", {});
    for (int i = 0; i < Sources::count; ++i)
    {
        slotIds[(size_t) i] = state.hasProperty ("overlaySlots") ? (i < ids.size() ? ids[i].trim() : juce::String())
                                                                 : e.getSlotSourceId (i);
        thickness[(size_t) i] = juce::jlimit (0, (int) thicknessChoices.size() - 1, i < widths.size() ? widths[i].getIntValue() : 1);
    }
    repaint();
}

void OverlayView::setAveragingIndex (int index)
{
    averagingIndex = juce::jlimit (0, (int) averagingChoices.size() - 1, index);
    const float seconds = averagingChoices[(size_t) averagingIndex];
    averagingButton.setButtonText ((seconds <= 0.0f ? juce::String ("Avg: off") : "Avg: " + juce::String (seconds, seconds < 1.0f ? 1 : 0) + " s")
                                   + juce::String::fromUTF8 (" \xe2\x96\xbe"));
    applyAveraging();
    settingsChanged();
}

/// Exponential averaging per analysis frame, set from the response time.
void OverlayView::applyAveraging()
{
    const float seconds = averagingChoices[(size_t) averagingIndex];
    const float frameSeconds = (float) hopSize / (float) sampleRate;
    const float amount = seconds <= 0.0f ? 0.0f : std::exp (-frameSeconds / seconds);
    for (auto& c : channels)
        for (auto& side : c.sides)
            side.analyzer.setAveraging (amount);
}

void OverlayView::setStyle (Style s)
{
    style = s;
    const char* labels[] { "Split", "Quiet blue", "3D" };
    styleButton.setButtonText (juce::String ("Background: ") + labels[(int) s] + juce::String::fromUTF8 (" \xe2\x96\xbe"));
    rebuildWaterfallImage();
    repaint();
    settingsChanged();
}

int OverlayView::getShownMask() const noexcept
{
    int mask = 0;
    for (int i = 0; i < Sources::count; ++i)
        if (shown[(size_t) i])
            mask |= 1 << i;
    return mask;
}

void OverlayView::setShownMask (int mask)
{
    for (int i = 0; i < Sources::count; ++i)
        shown[(size_t) i] = (mask >> i) & 1;
    repaint();
}

void OverlayView::prepare (double rate)
{
    sampleRate = rate;
    for (auto& c : channels)
    {
        for (auto& side : c.sides)
        {
            side.analyzer.prepare (FrequencyZoom::fftOrder (zoom, fftOrder), sampleRate);
            side.ring.assign ((size_t) side.analyzer.getFftSize(), 0.0f);
            side.frame.assign (side.ring.size(), 0.0f);
            side.ringWrite = side.samplesSinceFrame = 0;
        }
        c.trace.fill (-150.0f);
        c.peak.fill (-150.0f);
        c.peakAge.fill (0.0f);
    }
    applyAveraging();
}

void OverlayView::resetDisplay()
{
    for (auto& c : channels)
        for (auto& side : c.sides)
            side.analyzer.reset();
    for (auto& c : channels)
    {
        c.trace.fill (-150.0f);
        c.peak.fill (-150.0f);
    }
    std::fill (history.begin(), history.end(), -150.0f);
    std::fill (slices.begin(), slices.end(), -150.0f);
    pendingRows = 0;
    rebuildWaterfallImage();
    repaint();
}

bool OverlayView::pushSamples (Side& c, const float* samples, int n)
{
    bool fresh = false;
    const int size = (int) c.ring.size();
    for (int i = 0; i < n; ++i)
    {
        c.ring[(size_t) c.ringWrite] = samples[i];
        c.ringWrite = (c.ringWrite + 1) % size;

        if (++c.samplesSinceFrame >= hopSize)
        {
            c.samplesSinceFrame = 0;
            for (int k = 0; k < size; ++k)
                c.frame[(size_t) k] = c.ring[(size_t) ((c.ringWrite + k) % size)];
            c.analyzer.processFrame (c.frame.data());
            fresh = true;
        }
    }
    return fresh;
}

float OverlayView::sideLevel (const Side& c, float hzLo, float hzHi, bool peak) const noexcept
{
    const auto& data = peak ? c.analyzer.getPeakHoldDb() : c.analyzer.getMagnitudesDb();
    const int numBins = c.analyzer.getNumBins();
    const float binHz = (float) sampleRate / (float) c.analyzer.getFftSize();
    const float loBin = hzLo / binHz, hiBin = hzHi / binHz;

    // Narrower than a bin (the low end): interpolate between bins for a smooth line.
    if (hiBin - loBin < 1.0f)
    {
        const float pos = juce::jlimit (1.0f, (float) (numBins - 2), 0.5f * (loBin + hiBin));
        const int b = (int) pos;
        const float frac = pos - (float) b;
        return data[(size_t) b] + (data[(size_t) b + 1] - data[(size_t) b]) * frac;
    }

    const int lo = juce::jlimit (1, numBins - 1, (int) loBin);
    const int hi = juce::jlimit (lo, numBins - 1, (int) hiBin);

    float level = -150.0f;
    for (int b = lo; b <= hi; ++b)
        level = juce::jmax (level, data[(size_t) b]);
    return level;
}

float OverlayView::bandLevel (const Channel& c, float hzLo, float hzHi, bool peak) const noexcept
{
    const float left = sideLevel (c.sides[0], hzLo, hzHi, peak);
    if (! c.stereo)
        return left;
    const float right = sideLevel (c.sides[1], hzLo, hzHi, peak);
    const float power = 0.5f * (dbToPower (left) + dbToPower (right));
    return power > 0.0f ? 10.0f * std::log10 (power) : -150.0f;
}

bool OverlayView::isVisible (int source) const noexcept
{
    if (! enabled[(size_t) source])
        return false;
    if (solo >= 0)
        return solo == source;
    return shown[(size_t) source];
}

void OverlayView::update (MeterHub& hub)
{
    engine = &hub.getEngine();
    if (std::abs (engine->getSampleRate() - sampleRate) > 1.0)
        prepare (engine->getSampleRate());

    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    bool anyFresh = false;
    for (int s = 0; s < Sources::count; ++s)
    {
        auto config = engine->getSourceById (slotIds[(size_t) s]);
        if (slotIds[(size_t) s].isNotEmpty() && ! config.enabled)
        {
            slotIds[(size_t) s] = {};   // the source was removed from the library
            settingsChanged();
        }
        enabled[(size_t) s] = config.enabled;
        names[(size_t) s] = config.displayName (s);
        colours[(size_t) s] = config.colour;

        auto& c = channels[(size_t) s];
        if (! config.enabled || config.meter < 0)
        {
            enabled[(size_t) s] = false;
            continue;
        }

        const auto& state = hub.getState (config.meter);
        integrated[(size_t) s] = state.integrated.load();
        momentary[(size_t) s] = state.momentary.load();

        c.stereo = config.stereo;
        const auto& left = hub.getLeftSamples (config.meter);
        const auto& right = hub.getRightSamples (config.meter);
        bool fresh = pushSamples (c.sides[0], left.data(), (int) left.size());
        if (c.stereo)
            fresh = pushSamples (c.sides[1], right.data(), (int) right.size()) || fresh;
        if (! fresh)
            continue;

        anyFresh = true;

        // Trace: loudest bin in each log band, lightly smoothed so lines stay
        // readable. Smoothing averages power (not dB) and never lowers a point,
        // so a narrow tone reads at its true level at every frequency.
        std::array<float, tracePoints> raw {}, rawPeak {}, framePeak {};
        for (int i = 0; i < tracePoints; ++i)
        {
            const float lo = freqAt (((float) i - 0.5f) / (float) (tracePoints - 1));
            const float hi = freqAt (((float) i + 0.5f) / (float) (tracePoints - 1));
            raw[(size_t) i] = bandLevel (c, lo, hi, false);
            rawPeak[(size_t) i] = bandLevel (c, lo, hi, true);
        }
        for (int i = 0; i < tracePoints; ++i)
        {
            float sum = 0.0f, sumPeak = 0.0f;
            int count = 0;
            for (int k = juce::jmax (0, i - 2); k <= juce::jmin (tracePoints - 1, i + 2); ++k, ++count)
            {
                sum += dbToPower (raw[(size_t) k]);
                sumPeak += dbToPower (rawPeak[(size_t) k]);
            }
            const auto toDb = [count] (float power) { return power > 0.0f ? 10.0f * std::log10 (power / (float) count) : -150.0f; };
            c.trace[(size_t) i] = juce::jmax (raw[(size_t) i], toDb (sum));
            framePeak[(size_t) i] = juce::jmax (rawPeak[(size_t) i], toDb (sumPeak));
        }
        c.sides[0].analyzer.resetPeaks();
        c.sides[1].analyzer.resetPeaks();
        updatePeaks (c, framePeak, now);
    }

    if (anyFresh)
        addHistoryRow();

    repaint();
}

/// Peak hold per trace point: a new peak holds for the chosen time, then falls
/// back towards the live level. Infinite holds until the spectrum is clicked.
void OverlayView::updatePeaks (Channel& c, const std::array<float, tracePoints>& framePeak, double now)
{
    const float hold = peakChoices[(size_t) peakIndex];
    constexpr float fallDbPerSecond = 30.0f;
    const float dt = c.lastPeakUpdate > 0.0 ? (float) juce::jlimit (0.0, 0.5, now - c.lastPeakUpdate) : 0.0f;
    c.lastPeakUpdate = now;

    for (int i = 0; i < tracePoints; ++i)
    {
        auto& peak = c.peak[(size_t) i];
        auto& age = c.peakAge[(size_t) i];
        const float level = framePeak[(size_t) i];
        if (level >= peak)
        {
            peak = level;
            age = 0.0f;
        }
        else if (hold > 0.0f)
        {
            age += dt;
            if (age > hold)
                peak = juce::jmax (level, peak - fallDbPerSecond * dt);
        }
    }
}

/// One new line of the sum of the shown sources (power sum per frequency).
void OverlayView::addHistoryRow()
{
    historyNewest = (historyNewest + historyRows - 1) % historyRows;
    float* row = history.data() + (size_t) historyNewest * historyCols;

    for (int x = 0; x < historyCols; ++x)
    {
        const float lo = freqAt (((float) x - 0.5f) / (float) (historyCols - 1));
        const float hi = freqAt (((float) x + 0.5f) / (float) (historyCols - 1));

        float power = 0.0f;
        for (int s = 0; s < Sources::count; ++s)
            if (isVisible (s))
                power += dbToPower (bandLevel (channels[(size_t) s], lo, hi, false));

        row[x] = power > 0.0f ? 10.0f * std::log10 (power) : -150.0f;
    }

    commitRowTo3d (row);
    rebuildWaterfallImage();
}

/// Gathers rows into the pending 3D slice (loudest per column). Every few rows
/// the slice is committed: it never changes again, it only moves back.
void OverlayView::commitRowTo3d (const float* row)
{
    if (pendingRows == 0)
        pendingSlice.fill (-150.0f);

    for (int x = 0; x < sliceCols; ++x)
        pendingSlice[(size_t) x] = juce::jmax (pendingSlice[(size_t) x], row[x * 2], row[x * 2 + 1]);

    if (++pendingRows < rowsPerSlice)
        return;

    pendingRows = 0;
    sliceNewest = (sliceNewest + slices3d - 1) % slices3d;
    std::copy (pendingSlice.begin(), pendingSlice.end(), slices.begin() + (std::ptrdiff_t) sliceNewest * sliceCols);
}

void OverlayView::rebuildWaterfallImage()
{
    if (style == Style::grey3d)
        return;

    const juce::Image::BitmapData pixels (waterfall, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < historyRows; ++y)
    {
        const float* row = history.data() + (size_t) ((historyNewest + y) % historyRows) * historyCols;
        for (int x = 0; x < historyCols; ++x)
        {
            const float db = row[x];
            juce::Colour colour;
            if (style == Style::split)
            {
                const float v = std::pow (juce::jlimit (0.0f, 1.0f, (db - heatFloorDb()) / (heatTopDb - heatFloorDb())), 1.4f);
                colour = Theme::heat (0.92f * v);
            }
            else
            {
                const float v = std::pow (juce::jlimit (0.0f, 1.0f, (db - heatFloorDb()) / (heatTopDb - heatFloorDb())), 1.6f);
                const auto blue = juce::Colour::fromFloatRGBA ((20.0f + 60.0f * v) / 255.0f, (60.0f + 120.0f * v) / 255.0f,
                                                               (90.0f + 150.0f * v) / 255.0f, 1.0f);
                colour = Theme::face.interpolatedWith (blue, 0.55f * v);
            }
            pixels.setPixelColour (x, y, colour);
        }
    }
}

//==============================================================================
void OverlayView::resized()
{
    auto bounds = getLocalBounds().toFloat();
    const float sideWidth = juce::jlimit (220.0f, 360.0f, bounds.getWidth() * 0.18f);
    sidePanel = bounds.removeFromRight (sideWidth);
    bounds.removeFromRight (sidebarGap);
    mainPanel = bounds;

    styleButton.setBounds (juce::Rectangle<float> (mainPanel.getRight() - 186.0f, mainPanel.getY() + 2.0f, 180.0f,
                                                   Theme::titleHeight - 4.0f).toNearestInt());
    averagingButton.setBounds (styleButton.getBounds().translated (-124, 0).withWidth (118));
    peakButton.setBounds (averagingButton.getBounds().translated (-124, 0).withWidth (118));
    rangeButton.setBounds (peakButton.getBounds().translated (-134, 0).withWidth (128));
    zoomButton.setBounds (rangeButton.getBounds().translated (-186, 0).withWidth (180));
}

juce::Rectangle<float> OverlayView::plotArea (juce::Rectangle<float> face, bool withHzLabels) const
{
    return face.withTrimmedLeft (34.0f).withTrimmedRight (10.0f).withTrimmedTop (8.0f)
               .withTrimmedBottom (withHzLabels ? 18.0f : 6.0f);
}

void OverlayView::drawAxes (juce::Graphics& g, juce::Rectangle<float> face, juce::Rectangle<float> plot, bool hzLabels) const
{
    g.setFont (Theme::font (9.5f));

    const float bottom = bottomDb();
    const float step = plot.getHeight() < 140.0f ? 24.0f : 12.0f;
    for (float db = topDb; db >= bottom; db -= step)
    {
        const float y = juce::jmap (db, topDb, bottom, plot.getY(), plot.getBottom());
        g.setColour (Theme::grid);
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (Theme::textSecondary);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (face.getX() + 2.0f, y - 7.0f, 28.0f, 14.0f),
                    juce::Justification::centredRight);
    }

    for (const float hz : FrequencyZoom::marks (zoom))
    {
        const float x = plot.getX() + normAt (hz) * plot.getWidth();
        g.setColour (Theme::grid);
        g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
        if (hzLabels)
        {
            // Labels at the very ends of a zoom slide inwards so they never clip.
            const float centre = FrequencyZoom::clampLabelCentre (x, 16.0f, face.getX() + 4.0f, face.getRight() - 2.0f);
            g.setColour (Theme::textSecondary);
            g.drawText (FrequencyZoom::label (hz), juce::Rectangle<float> (centre - 20.0f, plot.getBottom() + 3.0f, 40.0f, 13.0f),
                        juce::Justification::centred);
        }
    }
}

float OverlayView::traceLevelAt (int source, float norm) const noexcept
{
    const auto& trace = channels[(size_t) source].trace;
    const float pos = juce::jlimit (0.0f, (float) (tracePoints - 1), norm * (float) (tracePoints - 1));
    const int i = juce::jmin ((int) pos, tracePoints - 2);
    const float frac = pos - (float) i;
    return trace[(size_t) i] + (trace[(size_t) i + 1] - trace[(size_t) i]) * frac;
}

/// The fill under the traces: each source's colour, strongest just under its
/// line and fading downward. Built at one column per trace point and drawn
/// stretched, so the fade stays smooth at any size.
void OverlayView::rebuildGlowImage (int numShown)
{
    const float bottom = bottomDb();
    const float strength = (numShown <= 1 ? 0.4f : numShown == 2 ? 0.32f : numShown <= 4 ? 0.24f : 0.18f)
                         * (style == Style::grey3d ? 0.6f : 1.0f);   // let the 3D show through
    constexpr float fadeDepth = 0.3f;   // of the plot height

    std::array<float, Sources::count * tracePoints> lineY {};
    for (int s = 0; s < Sources::count; ++s)
        for (int i = 0; i < tracePoints; ++i)
            lineY[(size_t) (s * tracePoints + i)]
                = (topDb - juce::jlimit (bottom, topDb, channels[(size_t) s].trace[(size_t) i])) / (topDb - bottom);

    const juce::Image::BitmapData pixels (glowImage, juce::Image::BitmapData::writeOnly);
    for (int r = 0; r < glowRows; ++r)
    {
        const float y = ((float) r + 0.5f) / (float) glowRows;
        for (int i = 0; i < tracePoints; ++i)
        {
            float red = 0.0f, green = 0.0f, blue = 0.0f, alpha = 0.0f;   // premultiplied
            for (int s = Sources::count - 1; s >= 0; --s)   // A last, so on top
            {
                if (! isVisible (s))
                    continue;
                const float d = y - lineY[(size_t) (s * tracePoints + i)];
                const float cover = juce::jlimit (0.0f, 1.0f, 1.0f + d * (float) glowRows);
                if (cover <= 0.0f || d > fadeDepth)
                    continue;
                const float f = 1.0f - juce::jmax (0.0f, d) / fadeDepth;
                const float a = strength * f * f * cover;
                const auto c = colours[(size_t) s];
                red   = c.getFloatRed()   * a + red   * (1.0f - a);
                green = c.getFloatGreen() * a + green * (1.0f - a);
                blue  = c.getFloatBlue()  * a + blue  * (1.0f - a);
                alpha = a + alpha * (1.0f - a);
            }
            pixels.setPixelColour (i, r, alpha > 0.0f ? juce::Colour::fromFloatRGBA (red / alpha, green / alpha, blue / alpha, alpha)
                                                      : juce::Colours::transparentBlack);
        }
    }
}

void OverlayView::drawTraces (juce::Graphics& g, juce::Rectangle<float> plot) const
{
    if (glow)
    {
        // Column i sits at x = i / (n - 1) of the plot, so widen the image by half a column each side.
        const float half = plot.getWidth() / (float) (tracePoints - 1) * 0.5f;
        g.saveState();
        g.reduceClipRegion (plot.toNearestInt());
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (glowImage, plot.expanded (half, 0.0f), juce::RectanglePlacement::stretchToFit);
        g.restoreState();
    }

    g.saveState();
    g.reduceClipRegion (plot.expanded (2.0f, 0.0f).withTrimmedTop (-4.0f).toNearestInt());

    // A drawn last, so it sits on top.
    for (int s = Sources::count - 1; s >= 0; --s)
    {
        if (! isVisible (s))
            continue;

        const auto& c = channels[(size_t) s];
        const float bottom = bottomDb();
        juce::Path line, peaks;
        for (int i = 0; i < tracePoints; ++i)
        {
            const float x = plot.getX() + (float) i / (float) (tracePoints - 1) * plot.getWidth();
            const float y = juce::jmap (juce::jlimit (bottom, topDb, c.trace[(size_t) i]), topDb, bottom, plot.getY(), plot.getBottom());
            const float py = juce::jmap (juce::jlimit (bottom, topDb, c.peak[(size_t) i]), topDb, bottom, plot.getY(), plot.getBottom());
            if (i == 0) { line.startNewSubPath (x, y); peaks.startNewSubPath (x, py); }
            else        { line.lineTo (x, y); peaks.lineTo (x, py); }
        }

        const auto colour = colours[(size_t) s];

        const float width = thicknessChoices[(size_t) thickness[(size_t) s]];

        // Peak hold: thin dashed line in the source colour.
        if (peakIndex != 0)
        {
            juce::Path dashed;
            const float dashes[] { 6.0f, 6.0f };
            juce::PathStrokeType (juce::jmax (1.0f, width * 0.45f)).createDashedStroke (dashed, peaks, dashes, 2);
            g.setColour (colour.withAlpha (0.6f));
            g.fillPath (dashed);
        }

        // Glow: a soft halo in the source colour, so the line reads from across a room.
        if (glow)
        {
            const std::pair<float, float> halo[] { { 12.0f, 0.06f }, { 7.0f, 0.1f }, { 3.5f, 0.2f } };
            for (const auto& [extra, alpha] : halo)
            {
                g.setColour (colour.withAlpha (alpha));
                g.strokePath (line, juce::PathStrokeType (width + extra, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        }

        // Dark outline keeps each trace readable where lines cross.
        g.setColour (juce::Colours::black.withAlpha (glow ? 0.7f : 1.0f));
        g.strokePath (line, juce::PathStrokeType (width + (glow ? 1.6f : 2.3f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (glow ? colour.brighter (0.15f) : colour);
        g.strokePath (line, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.restoreState();
}

/// Colour for a 3D ridge: grey when quiet, warming through the heat colours
/// as it gets louder, and fading with depth (t = 0 now, 1 oldest).
static juce::Colour ridgeColour (float level, float t) noexcept
{
    const float g = (30.0f + 190.0f * level) / 255.0f;
    const auto grey = juce::Colour::fromFloatRGBA (g, g, juce::jmin (1.0f, g + 0.025f), 1.0f);
    const float heat = 0.9f * std::pow (juce::jmax (0.0f, (level - 0.22f) / 0.78f), 0.8f);
    return grey.interpolatedWith (Theme::heat (0.42f + 0.56f * level), heat)
               .withMultipliedBrightness (1.0f - 0.9f * std::pow (t, 0.75f));
}

void OverlayView::drawGrey3d (juce::Graphics& g, juce::Rectangle<float> plot) const
{
    const float depthHeight = plot.getHeight() * 0.62f;
    const float amplitude = plot.getHeight() * 0.36f;
    const float floor3d = floor3dDb();

    // Back (oldest) to front (newest), so nearer ridges hide what is behind them.
    // Slices stack straight up with no perspective, so each frequency stays on
    // its own Hz mark at every depth.
    for (int k = slices3d - 1; k >= 0; --k)
    {
        const float t = (float) k / (float) (slices3d - 1);
        const float base = plot.getBottom() - 2.0f - t * depthHeight;
        const float height = amplitude * (1.0f - 0.15f * t);
        const float* row = this->slices.data() + (size_t) ((sliceNewest + k) % slices3d) * sliceCols;

        juce::Path ridge;
        juce::ColourGradient lit (juce::Colours::black, plot.getX(), base, juce::Colours::black, plot.getRight(), base, false);
        juce::ColourGradient face = lit;
        lit.clearColours();
        face.clearColours();

        for (int x = 0; x < sliceCols; ++x)
        {
            const float u = (float) x / (float) (sliceCols - 1);
            const float px = plot.getX() + u * plot.getWidth();
            const float level = std::pow (juce::jlimit (0.0f, 1.0f, (row[x] - floor3d) / (heatTopDb - floor3d)), 1.8f);
            const float py = base - level * height;
            if (x == 0) ridge.startNewSubPath (px, py);
            else        ridge.lineTo (px, py);

            if (x % 2 == 0)
            {
                const auto c = ridgeColour (level, t);
                // Quiet floor lines stay faint so the ridges carry the picture.
                lit.addColour (u, c.brighter (0.25f).withMultipliedAlpha ((0.12f + 0.88f * juce::jmin (1.0f, level * 4.0f))
                                                                          * (1.0f - 0.75f * t)));
                face.addColour (u, c.withMultipliedBrightness (0.45f));
            }
        }

        auto fill = ridge;
        fill.lineTo (plot.getRight(), base);
        fill.lineTo (plot.getX(), base);
        fill.closeSubPath();

        // Face: the ridge colour near the top, falling to black at the base.
        g.setGradientFill (face);
        g.fillPath (fill);
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.0f), 0.0f, base - height,
                                                 juce::Colour (0xff050607).withAlpha (0.92f), 0.0f, base, false));
        g.fillPath (fill);

        g.setGradientFill (lit);
        g.strokePath (ridge, juce::PathStrokeType (1.2f));
    }

    // "Now": the live sum as a bright ivory line at the front, moving every
    // frame while the slices behind it stay frozen.
    const float* live = history.data() + (size_t) historyNewest * historyCols;
    const float base = plot.getBottom() - 2.0f;
    juce::Path now;
    for (int x = 0; x < historyCols; ++x)
    {
        const float px = plot.getX() + (float) x / (float) (historyCols - 1) * plot.getWidth();
        const float level = std::pow (juce::jlimit (0.0f, 1.0f, (live[x] - floor3d) / (heatTopDb - floor3d)), 1.8f);
        const float py = base - level * amplitude;
        if (x == 0) now.startNewSubPath (px, py);
        else        now.lineTo (px, py);
    }
    g.setColour (Theme::needleAccent.withAlpha (0.12f));
    g.strokePath (now, juce::PathStrokeType (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (Theme::needleAccent.withAlpha (0.25f));
    g.strokePath (now, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (Theme::needleAccent);
    g.strokePath (now, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void OverlayView::paint (juce::Graphics& g)
{
    g.fillAll (Theme::background);

    int numShown = 0;
    for (int s = 0; s < Sources::count; ++s)
        numShown += isVisible (s) ? 1 : 0;

    auto title = "Spectrum overlay  " + juce::String (numShown) + (numShown == 1 ? " input" : " inputs");
    if (zoom != Zoom::full)
        title << juce::String::fromUTF8 ("  \xc2\xb7  ") << FrequencyZoom::name (zoom).toUpperCase() << " ZOOM";
    auto content = Theme::drawPanel (g, mainPanel, title, Theme::spectrumAccent).reduced (6.0f);

    if (style == Style::split)
    {
        auto top = content.removeFromTop (content.getHeight() * 0.58f);
        content.removeFromTop (6.0f);

        Theme::drawFace (g, top);
        const auto plot = plotArea (top, true);
        plotBounds = plot;
        if (glow)
            rebuildGlowImage (numShown);
        drawAxes (g, top, plot, true);
        drawTraces (g, plot);

        Theme::drawFace (g, content);
        const auto wf = content.withTrimmedLeft (34.0f).withTrimmedRight (10.0f).reduced (0.0f, 4.0f);
        waterfallBounds = wf;
        g.drawImage (waterfall, wf, juce::RectanglePlacement::stretchToFit);
        g.setColour (Theme::textSecondary);
        g.setFont (Theme::font (9.5f));
        g.drawText ("now", juce::Rectangle<float> (content.getX() + 4.0f, wf.getY(), 28.0f, 12.0f), juce::Justification::left);
        g.drawText ("time", juce::Rectangle<float> (content.getX() + 4.0f, wf.getBottom() - 12.0f, 28.0f, 12.0f), juce::Justification::left);
        g.setColour (Theme::textPrimary.withAlpha (0.8f));
        g.drawText ("sum of shown inputs", wf.withHeight (14.0f).withTrimmedRight (8.0f), juce::Justification::right);
    }
    else
    {
        Theme::drawFace (g, content);
        const auto plot = plotArea (content, true);
        plotBounds = plot;
        waterfallBounds = {};
        if (glow)
            rebuildGlowImage (numShown);

        if (style == Style::grey3d)
        {
            g.saveState();
            g.reduceClipRegion (plot.toNearestInt());
            drawGrey3d (g, plot);
            g.restoreState();
        }
        else
        {
            g.drawImage (waterfall, plot, juce::RectanglePlacement::stretchToFit);
        }

        drawAxes (g, content, plot, true);
        drawTraces (g, plot);
        g.setColour (Theme::textSecondary);
        g.setFont (Theme::font (9.5f));
        g.drawText ("background: sum of shown inputs over time", plot.withHeight (14.0f).withTrimmedRight (8.0f),
                    juce::Justification::right);
    }

    drawReadout (g);
    drawSidebar (g, sidePanel);
}

//==============================================================================
void OverlayView::setHover (juce::Point<float> position)
{
    const bool over = plotBounds.contains (position) || waterfallBounds.contains (position);
    setMouseCursor (over ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor);
    if (over == hovering && position == hoverPos)
        return;
    hovering = over;
    hoverPos = position;
    repaint();
}

void OverlayView::showReadoutAt (juce::Point<float> position) { setHover (position); }

void OverlayView::hideReadout()
{
    if (! hovering)
        return;
    hovering = false;
    repaint();
}

void OverlayView::mouseMove (const juce::MouseEvent& e) { setHover (e.position); }
void OverlayView::mouseDrag (const juce::MouseEvent& e) { setHover (e.position); }
void OverlayView::mouseExit (const juce::MouseEvent&)   { hideReadout(); }

namespace
{
    juce::String formatHz (float hz)
    {
        if (hz < 100.0f)  return juce::String (hz, 1);
        if (hz < 1000.0f) return juce::String (juce::roundToInt (hz));
        return juce::String (hz / 1000.0f, hz < 10000.0f ? 2 : 1) + "k";
    }

    /// The nearest note and how far off it is, e.g. "A4 +3".
    juce::String noteName (float hz)
    {
        const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const float midi = 69.0f + 12.0f * std::log2 (hz / 440.0f);
        const int note = juce::roundToInt (midi);
        const int cents = juce::roundToInt ((midi - (float) note) * 100.0f);
        return juce::String (names[((note % 12) + 12) % 12]) + juce::String (note / 12 - 1) + "  "
             + (cents >= 0 ? juce::String ("+") : juce::String::fromUTF8 ("\xe2\x88\x92")) + juce::String (std::abs (cents)) + "c";
    }
}

/// Hover: an ivory crosshair through the graph (and the waterfall in Split),
/// a dot where it crosses each trace, and a large Hz / dB readout with every
/// shown input's level at that frequency, loudest first.
void OverlayView::drawReadout (juce::Graphics& g) const
{
    if (! hovering || plotBounds.isEmpty())
        return;

    const auto plot = plotBounds;
    const float x = juce::jlimit (plot.getX(), plot.getRight(), hoverPos.x);
    const float norm = (x - plot.getX()) / plot.getWidth();
    const float hz = freqAt (norm);
    const float bottom = bottomDb();
    const bool inPlot = plot.contains (hoverPos);
    const float cursorDb = juce::jmap (hoverPos.y, plot.getY(), plot.getBottom(), topDb, bottom);

    const auto ivory = Theme::needleAccent;
    g.setColour (ivory.withAlpha (0.6f));
    g.drawLine (x, plot.getY(), x, plot.getBottom(), 1.0f);
    if (! waterfallBounds.isEmpty())
        g.drawLine (x, waterfallBounds.getY(), x, waterfallBounds.getBottom(), 1.0f);
    if (inPlot)
    {
        g.setColour (ivory.withAlpha (0.35f));
        g.drawLine (plot.getX(), hoverPos.y, plot.getRight(), hoverPos.y, 1.0f);
    }

    // Each shown input's level here, loudest first.
    std::vector<std::pair<float, int>> levels;
    for (int s = 0; s < Sources::count; ++s)
        if (isVisible (s))
            levels.push_back ({ traceLevelAt (s, norm), s });
    std::sort (levels.begin(), levels.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });

    for (const auto& [level, s] : levels)
    {
        if (level < bottom)
            continue;
        const float y = juce::jmap (juce::jmin (topDb, level), topDb, bottom, plot.getY(), plot.getBottom());
        g.setColour (juce::Colours::black);
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ x, y }));
        g.setColour (colours[(size_t) s]);
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ x, y }));
    }

    // The box sits in the top corner away from the cursor.
    const float rowH = 19.0f;
    const float boxW = 236.0f;
    const float boxH = 78.0f + rowH * (float) levels.size();
    const bool left = x > plot.getX() + plot.getWidth() * 0.6f;
    auto box = juce::Rectangle<float> (left ? plot.getX() + 10.0f : plot.getRight() - boxW - 10.0f, plot.getY() + 22.0f, boxW, boxH);

    g.setColour (Theme::panel.withAlpha (0.9f));
    g.fillRoundedRectangle (box, 4.0f);
    g.setColour (Theme::panelEdge);
    g.drawRoundedRectangle (box.reduced (0.5f), 4.0f, 1.0f);
    g.setColour (ivory);
    g.fillRect (box.withWidth (3.0f).reduced (0.0f, 4.0f));

    auto inner = box.reduced (12.0f, 8.0f);
    auto hzRow = inner.removeFromTop (36.0f);
    g.setColour (Theme::textPrimary);
    g.setFont (Theme::mono (32.0f, true));
    const auto hzText = formatHz (hz);
    const float hzWidth = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), hzText);
    g.drawText (hzText, hzRow, juce::Justification::centredLeft);
    g.setColour (Theme::textSecondary);
    g.setFont (Theme::font (13.0f, true));
    g.drawText ("Hz", hzRow.withTrimmedLeft (hzWidth + 5.0f).withTrimmedTop (10.0f), juce::Justification::centredLeft);
    g.setFont (Theme::mono (12.0f));
    g.drawText (noteName (hz), hzRow.withTrimmedTop (10.0f), juce::Justification::centredRight);

    auto dbRow = inner.removeFromTop (24.0f);
    g.setColour (inPlot ? ivory : Theme::textSecondary);
    g.setFont (Theme::mono (20.0f, true));
    g.drawText (inPlot ? juce::String (cursorDb, 1) : juce::String ("--"), dbRow.removeFromLeft (90.0f), juce::Justification::centredLeft);
    g.setColour (Theme::textSecondary);
    g.setFont (Theme::font (11.0f));
    g.drawText ("dBFS  cursor", dbRow, juce::Justification::centredLeft);

    inner.removeFromTop (4.0f);
    for (const auto& [level, s] : levels)
    {
        auto row = inner.removeFromTop (rowH);
        g.setColour (colours[(size_t) s]);
        g.fillRoundedRectangle (row.removeFromLeft (14.0f).withSizeKeepingCentre (14.0f, 10.0f), 2.0f);
        row.removeFromLeft (6.0f);
        g.setFont (Theme::mono (13.0f, true));
        g.setColour (level >= bottom ? Theme::textPrimary : Theme::textSecondary);
        g.drawText (level >= bottom ? juce::String (level, 1) : juce::String ("--"), row.removeFromRight (56.0f),
                    juce::Justification::centredRight);
        g.setColour (Theme::textSecondary);
        g.setFont (Theme::font (12.0f));
        g.drawText (Sources::letter (s) + "  " + names[(size_t) s], row, juce::Justification::centredLeft, true);
    }
}

void OverlayView::drawSidebar (juce::Graphics& g, juce::Rectangle<float> area)
{
    auto content = Theme::drawPanel (g, area, "Inputs", Theme::textSecondary).reduced (6.0f);

    for (auto& r : eyeRects) r = {};
    for (auto& r : soloRects) r = {};
    for (auto& r : nameRects) r = {};
    for (auto& r : thickRects) r = {};

    // All six slots are always listed; click a name to swap in another source.
    const float gap = 5.0f;
    const float rowHeight = juce::jmin (88.0f, (content.getHeight() - gap * (float) (Sources::count - 1)) / (float) Sources::count);

    for (int s = 0; s < Sources::count; ++s)
    {
        if (! enabled[(size_t) s])
        {
            auto row = content.removeFromTop (rowHeight);
            content.removeFromTop (gap);
            nameRects[(size_t) s] = row;
            g.setColour (Theme::face.withAlpha (0.6f));
            g.fillRoundedRectangle (row, 3.0f);
            g.setColour (Theme::panelEdge);
            g.drawRoundedRectangle (row.reduced (0.5f), 3.0f, 1.0f);
            g.setColour (Theme::textSecondary);
            g.setFont (Theme::font (12.0f));
            g.drawText (Sources::letter (s) + juce::String::fromUTF8 ("   + Pick a source \xe2\x96\xbe"), row.reduced (12.0f, 0.0f),
                        juce::Justification::centredLeft);
            continue;
        }

        auto row = content.removeFromTop (rowHeight);
        content.removeFromTop (gap);

        const auto colour = colours[(size_t) s];
        const bool visible = isVisible (s);

        Theme::drawFace (g, row);
        g.setColour (visible ? colour : colour.withAlpha (0.3f));
        g.fillRect (row.withWidth (4.0f));

        auto inner = row.withTrimmedLeft (10.0f).reduced (4.0f, 6.0f);
        auto head = inner.removeFromTop (18.0f);

        auto badge = head.removeFromLeft (18.0f);
        g.setColour (visible ? colour : colour.withAlpha (0.35f));
        g.fillRoundedRectangle (badge, 3.0f);
        g.setColour (juce::Colours::black);
        g.setFont (Theme::font (11.0f, true));
        g.drawText (Sources::letter (s), badge, juce::Justification::centred);

        auto soloBox = head.removeFromRight (18.0f);
        head.removeFromRight (6.0f);
        auto eyeBox = head.removeFromRight (18.0f);
        head.removeFromRight (6.0f);
        auto thickBox = head.removeFromRight (24.0f);
        soloRects[(size_t) s] = soloBox;
        eyeRects[(size_t) s] = eyeBox;
        thickRects[(size_t) s] = thickBox;

        // Line thickness: a sample of this slot's line; click for the menu.
        g.setColour (juce::Colour (0xff3a3f47));
        g.fillRoundedRectangle (thickBox, 3.0f);
        g.setColour (colour);
        const float lw = juce::jmin (thickBox.getHeight() - 6.0f, thicknessChoices[(size_t) thickness[(size_t) s]]);
        g.fillRoundedRectangle (thickBox.reduced (4.0f, 0.0f).withSizeKeepingCentre (thickBox.getWidth() - 8.0f, lw), lw * 0.5f);

        g.setColour (solo == s ? Theme::levelYellow : juce::Colour (0xff3a3f47));
        g.fillRoundedRectangle (soloBox, 3.0f);
        g.setColour (solo == s ? juce::Colours::black : Theme::textPrimary);
        g.drawText ("S", soloBox, juce::Justification::centred);

        g.setColour (shown[(size_t) s] ? Theme::textPrimary : Theme::textSecondary.withAlpha (0.5f));
        g.drawRoundedRectangle (eyeBox.reduced (0.5f), 3.0f, 1.0f);
        g.drawEllipse (eyeBox.withSizeKeepingCentre (12.0f, 7.0f), 1.2f);
        g.fillEllipse (eyeBox.withSizeKeepingCentre (4.0f, 4.0f));
        if (! shown[(size_t) s])
            g.drawLine (eyeBox.getX() + 3.0f, eyeBox.getBottom() - 3.0f, eyeBox.getRight() - 3.0f, eyeBox.getY() + 3.0f, 1.2f);

        nameRects[(size_t) s] = head;
        g.setColour (Theme::textPrimary);
        g.setFont (Theme::font (12.5f, true));
        g.drawText (names[(size_t) s] + juce::String::fromUTF8 (" \xe2\x96\xbe"), head.withTrimmedLeft (8.0f).withTrimmedRight (4.0f),
                    juce::Justification::centredLeft, true);

        if (inner.getHeight() < 30.0f)
            continue;

        auto readings = inner.removeFromBottom (30.0f);
        auto intArea = readings.removeFromLeft (juce::jmin (130.0f, readings.getWidth() * 0.45f));
        const float integ = integrated[(size_t) s];
        g.setColour (Theme::textSecondary);
        g.setFont (Theme::font (9.5f, true));
        g.drawText ("INT", intArea.removeFromLeft (26.0f), juce::Justification::centredLeft);
        g.setColour (std::isfinite (integ) && integ > -18.0f ? Theme::levelRed : Theme::levelGreen);
        g.setFont (Theme::mono (19.0f, true));
        g.drawText (Theme::formatDb (integ), intArea, juce::Justification::centredLeft);

        const float mom = momentary[(size_t) s];
        auto bar = readings.reduced (4.0f, 0.0f).withTrimmedTop (16.0f).withHeight (8.0f);
        g.setColour (Theme::textSecondary);
        g.setFont (Theme::font (9.0f));
        g.drawText ("M " + Theme::formatDb (mom), bar.translated (0.0f, -15.0f).withHeight (13.0f), juce::Justification::left);
        g.setColour (juce::Colour (0xff101418));
        g.fillRect (bar);
        const float frac = std::isfinite (mom) ? juce::jlimit (0.0f, 1.0f, (mom + 42.0f) / 42.0f) : 0.0f;
        g.setColour (colour);
        g.fillRect (bar.withWidth (bar.getWidth() * frac));
    }
}

void OverlayView::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.position;
    for (int s = 0; s < Sources::count; ++s)
    {
        if (eyeRects[(size_t) s].contains (p))
        {
            shown[(size_t) s] = ! shown[(size_t) s];
            settingsChanged();
            repaint();
            return;
        }
        if (thickRects[(size_t) s].contains (p))
        {
            showThicknessMenu (s);
            return;
        }
        if (soloRects[(size_t) s].contains (p))
        {
            solo = (solo == s) ? -1 : s;
            repaint();
            return;
        }
        if (nameRects[(size_t) s].contains (p))
        {
            showSlotMenu (s);
            return;
        }
    }

    if (plotBounds.contains (p))
        clearPeaks();
}

void OverlayView::showThicknessMenu (int slot)
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("Line thickness, slot " + Sources::letter (slot));
    const char* labels[] { "Thin", "Normal", "Thick", "Heavy" };
    for (int i = 0; i < (int) thicknessChoices.size(); ++i)
        menu.addItem (labels[i], true, i == thickness[(size_t) slot], [this, slot, i] { setThickness (slot, i); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (thickRects[(size_t) slot].toNearestInt())));
}

void OverlayView::showSlotMenu (int slot)
{
    if (engine == nullptr)
        return;

    juce::PopupMenu menu;
    menu.addSectionHeader ("Slot " + Sources::letter (slot));
    const auto current = slotIds[(size_t) slot];
    for (const auto& def : engine->getLibrary())
    {
        juce::PopupMenu::Item item (def.name + "   (" + (def.stereo ? "stereo " : "mono ") + def.channelText() + ")");
        item.setColour (def.colour);
        item.setTicked (def.id == current);
        const auto id = def.id;
        item.setAction ([this, slot, id] { setSlot (slot, id); });
        menu.addItem (item);
    }
    menu.addSeparator();
    menu.addItem ("Empty this slot", current.isNotEmpty(), false, [this, slot] { setSlot (slot, {}); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (nameRects[(size_t) slot].toNearestInt())));
}
