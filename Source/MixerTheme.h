#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

// ============================================================================
// Paleta, métricas e helpers numéricos da aba MIXER.
// Valores em múltiplos de 4 px; raios 4 (controles), 6 (containers), 0 (réguas).
// ============================================================================
namespace MixerTheme
{
    // ---------------- Paleta (hexadecimal exato do briefing) ----------------
    inline const juce::Colour bg           { 0xff12151B };   // fundo geral / viewport
    inline const juce::Colour panel        { 0xff181C24 };   // painéis / containers
    inline const juce::Colour surface      { 0xff1F242E };   // strips em repouso
    inline const juce::Colour interactive  { 0xff272E3B };   // hover / botões
    inline const juce::Colour well         { 0xff0E1116 };   // poços de fader/medidor
    inline const juce::Colour border       { 0xff2C3442 };   // borda padrão 1px
    inline const juce::Colour borderSubtle { 0xff232A36 };   // separador interno
    inline const juce::Colour focus        { 0xff38BDF8 };   // foco / seleção / aba ativa
    inline const juce::Colour textPrimary  { 0xffF1F5F9 };
    inline const juce::Colour textSecondary{ 0xff94A3B8 };
    inline const juce::Colour textTertiary { 0xff64748B };
    inline const juce::Colour textNumeric  { 0xffE2E8F0 };

    inline const juce::Colour soloBg       { 0xffF59E0B };
    inline const juce::Colour soloText     { 0xff111318 };
    inline const juce::Colour soloBorder   { 0xffD97706 };
    inline const juce::Colour muteBg       { 0xffEF4444 };
    inline const juce::Colour muteText     { 0xffffffff };
    inline const juce::Colour muteBorder   { 0xffDC2626 };
    inline const juce::Colour recBg        { 0xffE11D48 };
    inline const juce::Colour recText      { 0xffffffff };
    inline const juce::Colour recBorder    { 0xffBE123C };
    inline const juce::Colour ledOn        { 0xff22C55E };
    inline const juce::Colour ledOff       { 0xff475569 };
    inline const juce::Colour amber        { 0xffFBBF24 };
    inline const juce::Colour danger       { 0xffEF4444 };

    // Gradiente dos medidores (Peak / RMS).
    inline const juce::Colour meterLow     { 0xff10B981 };
    inline const juce::Colour meterGreen   { 0xff22C55E };
    inline const juce::Colour meterLime    { 0xff84CC16 };
    inline const juce::Colour meterYellow  { 0xffEAB308 };
    inline const juce::Colour meterOrange  { 0xffF59E0B };
    inline const juce::Colour meterHot     { 0xffF97316 };
    inline const juce::Colour meterRed     { 0xffEF4444 };

    // ---------------- Métricas globais ----------------
    constexpr int grid                = 4;
    constexpr int topBarHeight        = 52;
    constexpr int faderFlipBarHeight  = 30;   // seletor Fader Flip / Sends-on-Faders
    constexpr int inspectorHeight     = 250;
    constexpr int controlHeight       = 26;
    constexpr int stripHeaderHeight   = 42;
    constexpr int stripSmHeight       = 44;
    constexpr int stripSlotsHeight    = 96;
    constexpr int sendRowHeight       = 18;
    constexpr int sendRowCount        = 6;    // Bus 1..6
    constexpr int sendRowGap          = 3;
    constexpr int stripSendsHeight    = sendRowCount * sendRowHeight + (sendRowCount - 1) * sendRowGap;
    constexpr int stripFooterHeight   = 38;
    constexpr int stripMinMeterHeight = 140;
    constexpr int monoStripWidth      = 82;
    constexpr int auxStripWidth       = 104;
    constexpr int masterStripWidth    = 116;
    constexpr int stripGap            = 6;
    constexpr int masterSeparator     = 12;
    constexpr int meterScaleWidth     = 22;
    constexpr int monoMeterWidth      = 10;
    constexpr int masterMeterWidth    = 10;
    constexpr int auxMeterWidth       = 8;
    constexpr int slotHeight          = 21;
    constexpr int slotGap             = 4;

    // Total das 16 strips mono + AUX dentro do viewport:
    // 16*82 + 15*6 = 1402; + 6 (gap antes do AUX) + 104 = 1512.
    constexpr int mixerContentWidth   = 16 * monoStripWidth + 15 * stripGap
                                       + stripGap + auxStripWidth;

    // ---------------- Tipografia ----------------
    inline juce::Font uiFont (float height, bool bold = false)
    {
        return juce::Font (height, bold ? juce::Font::bold : juce::Font::plain);
    }

    inline juce::Font monoFont (float height, bool bold = false)
    {
        return juce::Font (juce::Font::getDefaultMonospacedFontName(), height,
                           bold ? juce::Font::bold : juce::Font::plain);
    }

    // ---------------- Escala do fader X Air (0..1 <-> dB) ----------------
    // Mesma curva usada pela mesa (e pelo código anterior do mixer):
    //   f >= 0.5    -> 40f - 30
    //   f >= 0.25   -> 80f - 50
    //   f >= 0.0625 -> 160f - 70
    //   senão       -> 480f - 90
    inline float xairFaderToDb (float f)
    {
        f = juce::jlimit (0.0f, 1.0f, f);

        if (f <= 0.0f)
            return -90.0f;

        if (f >= 0.5f)    return f * 40.0f - 30.0f;
        if (f >= 0.25f)   return f * 80.0f - 50.0f;
        if (f >= 0.0625f) return f * 160.0f - 70.0f;
        return f * 480.0f - 90.0f;
    }

    inline float dbToXairFader (float db)
    {
        double f = 0.0;

        if (db >= -10.0f)      f = ((double) db + 30.0) / 40.0;
        else if (db >= -30.0f) f = ((double) db + 50.0) / 80.0;
        else if (db >= -60.0f) f = ((double) db + 70.0) / 160.0;
        else                  f = ((double) db + 90.0) / 480.0;

        return (float) juce::jlimit (0.0, 1.0, f);
    }

    // ---------------- Escala dos medidores ----------------
    // Faixa completa do fader X Air: 0 = -inf (-90 dB), 1 = +10 dB.
    constexpr float meterFloorDb = -90.0f;
    constexpr float meterCeilDb  = 10.0f;

    // dB -> posição 0 (fundo) .. 1 (topo) na escala do medidor.
    inline float meterPosition (float db)
    {
        return juce::jlimit (0.0f, 1.0f, (db - meterFloorDb) / (meterCeilDb - meterFloorDb));
    }

    inline float meterPosToDb (float pos01)
    {
        return meterFloorDb + juce::jlimit (0.0f, 1.0f, pos01) * (meterCeilDb - meterFloorDb);
    }

    // ---------------- Formatação numérica ----------------
    inline juce::String formatDb (float db)
    {
        if (db <= -89.9f)
            return juce::String::fromUTF8 ("-inf");

        return juce::String (db, 1);
    }

    inline juce::String formatPeakDbfs (float peakDb)
    {
        return "PK " + formatDb (peakDb) + " dBFS";
    }

    inline juce::String formatLufs (float lufs)
    {
        if (lufs <= -69.9f)
            return juce::String::fromUTF8 ("-\xE2\x88\x9E LUFS");   // -∞

        return juce::String (lufs, 1) + " LUFS";
    }

    // mm:ss.cc
    inline juce::String formatClock (double seconds)
    {
        const auto total = juce::jmax (0.0, seconds);
        const long long cs = (long long) std::floor (total * 100.0 + 0.5);
        const int mins = (int) (cs / 6000);
        const int secs = (int) ((cs / 100) % 60);
        const int cent = (int) (cs % 100);

        return juce::String (mins).paddedLeft ('0', 2) + ":"
             + juce::String (secs).paddedLeft ('0', 2) + "."
             + juce::String (cent).paddedLeft ('0', 2);
    }
}
