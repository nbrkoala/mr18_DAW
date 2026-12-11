#pragma once

#include "Utf8Trans.h"
#include "Session.h"
#include "MR18Osc.h"
#include "XAirParams.h"
#include "EqPresets.h"
#include "CompPresets.h"
#include "GatePresets.h"
#include "ChannelEditor.h"

// ============================================================================
// Dialog genérico para editar um parâmetro do canal
// ============================================================================
class ParameterEditorDialog : public juce::Component
{
public:
    enum class ParamType { Toggle, Slider, Combo };

    ParameterEditorDialog (const juce::String& title, ParamType type,
                           double currentValue, double minVal, double maxVal,
                           const juce::StringArray& choices,
                           std::function<void (double)> onConfirm)
        : paramType (type), onConfirmCallback (onConfirm)
    {
        setSize (300, type == ParamType::Combo ? 130 : 160);
        setName (title);

        // Label do título
        titleLabel.setText (title, juce::dontSendNotification);
        titleLabel.setFont (juce::Font (14.0f, juce::Font::bold));
        titleLabel.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (titleLabel);

        if (type == ParamType::Toggle)
        {
            toggleButton.setButtonText (TRANS ("Ligado"));
            toggleButton.setToggleState (currentValue >= 0.5, juce::dontSendNotification);
            toggleButton.onClick = [this] { valueLabel.setText (toggleButton.getToggleState() ? "ON" : "OFF", juce::dontSendNotification); };
            addAndMakeVisible (toggleButton);
        }
        else if (type == ParamType::Combo)
        {
            comboBox.addItemList (choices, 1);
            comboBox.setSelectedId (juce::jlimit (1, choices.size(), (int) std::round (currentValue + 1)));
            addAndMakeVisible (comboBox);
        }
        else // Slider
        {
            slider.setSliderStyle (juce::Slider::LinearHorizontal);
            slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
            slider.setRange (minVal, maxVal, (maxVal - minVal) / 1000.0);
            slider.setValue (currentValue, juce::dontSendNotification);
            slider.onValueChange = [this] { valueLabel.setText (juce::String (slider.getValue(), 2), juce::dontSendNotification); };
            addAndMakeVisible (slider);

            valueLabel.setText (juce::String (currentValue, 2), juce::dontSendNotification);
            valueLabel.setJustificationType (juce::Justification::centredRight);
            valueLabel.setFont (juce::Font (12.0f));
            addAndMakeVisible (valueLabel);
        }

        // Botões OK/Cancel
        okButton.setButtonText (TRANS ("OK"));
        okButton.onClick = [this] { confirmAndClose(); };
        addAndMakeVisible (okButton);

        cancelButton.setButtonText (TRANS ("Cancelar"));
        cancelButton.onClick = [this]
        {
            if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
                dw->exitModalState (0);
        };
        addAndMakeVisible (cancelButton);
    }

    ~ParameterEditorDialog() override = default;

    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        titleLabel.setBounds (r.removeFromTop (28));

        if (paramType == ParamType::Toggle)
        {
            toggleButton.setBounds (r.removeFromTop (30));
        }
        else if (paramType == ParamType::Combo)
        {
            comboBox.setBounds (r.removeFromTop (30));
        }
        else
        {
            slider.setBounds (r.removeFromTop (36));
            valueLabel.setBounds (r.removeFromTop (24));
        }

        r.removeFromTop (12);
        auto btnRow = r.removeFromBottom (30);
        cancelButton.setBounds (btnRow.removeFromRight (100));
        btnRow.removeFromRight (8);
        okButton.setBounds (btnRow.removeFromRight (100));
    }

    void confirmAndClose()
    {
        double result = 0.0;

        if (paramType == ParamType::Toggle)
            result = toggleButton.getToggleState() ? 1.0 : 0.0;
        else if (paramType == ParamType::Combo)
            result = comboBox.getSelectedId() - 1;
        else
            result = slider.getValue();

        if (onConfirmCallback)
            onConfirmCallback (result);

        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState (1);
    }

private:
    ParamType paramType;
    std::function<void (double)> onConfirmCallback;

    juce::Label titleLabel;
    juce::ToggleButton toggleButton;
    juce::ComboBox comboBox;
    juce::Slider slider;
    juce::Label valueLabel;
    juce::TextButton okButton, cancelButton;
};

// ============================================================================
// Botão de slot de plugin: esquerdo abre/adiciona; direito abre o menu do slot.
class PluginSlotButton : public TextButton
{
public:
    std::function<void()> onRightClick;

    void mouseDown (const MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onRightClick) onRightClick();
            return;
        }
        TextButton::mouseDown (e);
    }

    void mouseUp (const MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;
        TextButton::mouseUp (e);
    }
};

// Uma faixa do mixer: nome editável, mute, fader e indicação da fonte.
class MixerStrip : public Component
{
public:
    std::function<void()> onSelect;
    std::function<void (int slot)> onPluginRightClick;
    std::function<void (const String&)> onChannelParamSelected;
    std::function<void (int ch, int paramId, double value)> onParamChanged;
    Session* sessionPtr = nullptr;
    MR18Osc* oscPtr = nullptr;
    Player* playerPtr = nullptr;
    bool selected = false;
    int channelIndex = -1;
    Colour channelColour = Colours::white;

    Label number;
    TextEditor name;
    TextButton mute { "M" };
    PluginSlotButton pluginBtn, pluginBtn2, pluginBtn3, pluginBtn4, pluginBtn5;
    Slider fader;
    Label db, src;

    // Converte índice de cor X Air (0..15) para JUCE Colour
    static Colour xairColor (int idx)
    {
        static const uint32_t cols[16] = {
            0xff888888,  // 0  Cinza (off)
            0xffe03030,  // 1  Vermelho
            0xff30e030,  // 2  Verde
            0xffe0e030,  // 3  Amarelo
            0xff3080e0,  // 4  Azul
            0xffe030e0,  // 5  Magenta
            0xff30e0e0,  // 6  Ciano
            0xffe0e0e0,  // 7  Branco
            0xffb02020,  // 8  Vermelho escuro
            0xff20b020,  // 9  Verde escuro
            0xffb0b020,  // 10 Amarelo escuro
            0xff2050b0,  // 11 Azul escuro
            0xffb020b0,  // 12 Magenta escuro
            0xff20b0b0,  // 13 Ciano escuro
            0xffb0b0b0,  // 14 Cinza claro
            0xff404040   // 15 Cinza escuro
        };
        return idx >= 0 && idx < 16 ? Colour (cols[idx]) : Colours::white;
    }

    MixerStrip()
    {
        name.setMultiLine (false);
        name.setReturnKeyStartsNewLine (false);
        name.setInputRestrictions (12);   // a mesa aceita nomes de até 12 caracteres
        name.setJustification (Justification::centred);
        name.applyFontToAllText (Font (13.0f, Font::bold));
        name.setBorder (BorderSize<int> (0));   // sem borda interna: texto ocupa toda a caixa

        mute.setClickingTogglesState (true);
        // discreto: pequeno; vermelho escuro inativo, vermelho forte ativo
        mute.setColour (TextButton::buttonOnColourId, Colour (0xffe02020));   // vermelho forte
        mute.setColour (TextButton::buttonColourId,   Colour (0xff5a1f1f));   // escuro

        fader.setSliderStyle (Slider::LinearVertical);
        fader.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
        fader.setRange (0.0, 1.0, 0.001);
        fader.setValue (0.75, dontSendNotification);
        fader.setDoubleClickReturnValue (true, 0.75);
        fader.setSliderSnapsToMousePosition (false);
        fader.setColour (Slider::trackColourId, Colour (0xff11151a));
        fader.setColour (Slider::thumbColourId, Colour (0xffe8eef2));
        fader.setColour (Slider::backgroundColourId, Colours::transparentBlack);
        fader.setColour (Slider::trackColourId, Colours::transparentBlack);
        fader.setColour (Slider::thumbColourId, Colours::transparentBlack);

        number.setJustificationType (Justification::centred);
        number.setFont (Font (12.0f, Font::bold));
        number.setColour (Label::textColourId, Colour (0xffffc540));

        for (auto* l : { &db, &src })
        {
            l->setJustificationType (Justification::centred);
            l->setFont (Font (11.0f));
        }

        addAndMakeVisible (number);
        addAndMakeVisible (name);
        addAndMakeVisible (mute);
        addAndMakeVisible (pluginBtn);
        addAndMakeVisible (pluginBtn2);
        addAndMakeVisible (pluginBtn3);
        addAndMakeVisible (pluginBtn4);
        addAndMakeVisible (pluginBtn5);
        addAndMakeVisible (fader);
        addAndMakeVisible (db);
        addAndMakeVisible (src);

        pluginBtn.onRightClick  = [this] { if (onPluginRightClick) onPluginRightClick (0); };
        pluginBtn2.onRightClick = [this] { if (onPluginRightClick) onPluginRightClick (1); };
        pluginBtn3.onRightClick = [this] { if (onPluginRightClick) onPluginRightClick (2); };
        pluginBtn4.onRightClick = [this] { if (onPluginRightClick) onPluginRightClick (3); };
        pluginBtn5.onRightClick = [this] { if (onPluginRightClick) onPluginRightClick (4); };

        addMouseListener (this, true);   // clicar em qualquer parte da faixa seleciona o canal
    }

    bool eventInsidePlugins (const MouseEvent& e) const
    {
        auto* source = e.originalComponent;

        auto insideSlot = [source] (const Component& slot)
        {
            return source == &slot || (source != nullptr && slot.isParentOf (source));
        };

        if (insideSlot (pluginBtn) || insideSlot (pluginBtn2)
            || insideSlot (pluginBtn3) || insideSlot (pluginBtn4)
            || insideSlot (pluginBtn5))
            return true;

        // Como os eventos dos filhos são encaminhados para a faixa,
        // verifica também espaços entre slots e origem restaurada.
        const auto clickedPos = e.getScreenPosition();
        const auto pluginArea = pluginBtn.getScreenBounds()
                                    .getUnion (pluginBtn2.getScreenBounds())
                                    .getUnion (pluginBtn3.getScreenBounds())
                                    .getUnion (pluginBtn4.getScreenBounds())
                                    .getUnion (pluginBtn5.getScreenBounds());

        return pluginArea.contains (clickedPos);
    }

    void mouseDown (const MouseEvent& e) override
    {
        if (onSelect) onSelect();

        // Botão direito fora da área de plugins -> abre Channel Editor.
        // Slots de plugins têm handlers próprios (menu de slot / editor do plugin);
        // `addMouseListener(this, true)` também encaminha eventos dos filhos.
        if (e.mods.isPopupMenu() && ! eventInsidePlugins (e))
        {
            showChannelEditor (*sessionPtr, *oscPtr, *playerPtr, channelIndex);
        }
    }

    void showChannelParamMenu (const MouseEvent& e)
    {
        juce::ignoreUnused (e);
        juce::PopupMenu menu;

        // Top: Open Channel Editor
        menu.addItem (500, TRANS ("Abrir Channel Editor..."));
        menu.addSeparator();

        // Grupo "Input"
        juce::PopupMenu inputMenu;
        inputMenu.addItem (100, TRANS ("Gain"));
        inputMenu.addItem (101, TRANS ("Phantom 48V"));
        inputMenu.addItem (102, TRANS ("Polarity"));
        inputMenu.addItem (103, TRANS ("Low Cut"));

        // Grupo "Gate" com presets
        juce::PopupMenu gateMenu;
        gateMenu.addItem (200, TRANS ("Gate On/Off"));
        gateMenu.addItem (201, TRANS ("Threshold"));
        gateMenu.addItem (202, TRANS ("Range"));
        gateMenu.addItem (203, TRANS ("Attack"));
        gateMenu.addItem (204, TRANS ("Hold"));
        gateMenu.addItem (205, TRANS ("Release"));
        gateMenu.addSeparator();

        // Gate Presets
        juce::PopupMenu gatePresetsMenu;
        for (const auto& cat : GatePresets::getCategories())
        {
            juce::PopupMenu catMenu;
            for (const auto& presetName : GatePresets::getNamesForCategory (cat))
                catMenu.addItem (2000 + static_cast<int> (GatePresets::findByName(presetName) - GatePresets::presets), presetName);
            gatePresetsMenu.addSubMenu (cat, catMenu);
        }
        gateMenu.addSubMenu (TRANS ("Presets..."), gatePresetsMenu);

        // Grupo "Comp" com presets e Auto Time
        juce::PopupMenu compMenu;
        compMenu.addItem (300, TRANS ("Comp On/Off"));
        compMenu.addItem (301, TRANS ("Threshold"));
        compMenu.addItem (302, TRANS ("Ratio"));
        compMenu.addItem (303, TRANS ("Knee"));
        compMenu.addItem (304, TRANS ("Makeup Gain"));
        compMenu.addItem (305, TRANS ("Attack"));
        compMenu.addItem (306, TRANS ("Release"));
        compMenu.addItem (307, TRANS ("Mix"));
        compMenu.addItem (308, TRANS ("Auto Time (Attack/Release)"));  // NOVO
        compMenu.addSeparator();

        // Comp Presets
        juce::PopupMenu compPresetsMenu;
        for (const auto& cat : CompPresets::getCategories())
        {
            juce::PopupMenu catMenu;
            for (const auto& presetName : CompPresets::getNamesForCategory (cat))
                catMenu.addItem (3000 + static_cast<int> (CompPresets::findByName(presetName) - CompPresets::presets), presetName);
            compPresetsMenu.addSubMenu (cat, catMenu);
        }
        compMenu.addSubMenu (TRANS ("Presets..."), compPresetsMenu);

        // Grupo "EQ" com presets
        juce::PopupMenu eqMenu;
        for (int band = 1; band <= 4; ++band)
        {
            juce::PopupMenu bandMenu;
            bandMenu.addItem (400 + band * 10 + 0, TRANS ("Band") + " " + String (band) + " " + TRANS ("Type"));
            bandMenu.addItem (400 + band * 10 + 1, TRANS ("Band") + " " + String (band) + " " + TRANS ("Frequency"));
            bandMenu.addItem (400 + band * 10 + 2, TRANS ("Band") + " " + String (band) + " " + TRANS ("Gain"));
            bandMenu.addItem (400 + band * 10 + 3, TRANS ("Band") + " " + String (band) + " " + TRANS ("Q"));
            eqMenu.addSubMenu (TRANS ("Band") + " " + String (band), bandMenu);
        }
        eqMenu.addSeparator();
        eqMenu.addItem (450, TRANS ("EQ On/Off"));
        eqMenu.addSeparator();

        // EQ Presets
        juce::PopupMenu eqPresetsMenu;
        for (const auto& cat : EqPresets::getCategories())
        {
            juce::PopupMenu catMenu;
            for (const auto& presetName : EqPresets::getNamesForCategory (cat))
                catMenu.addItem (4000 + static_cast<int> (EqPresets::findByName(presetName) - EqPresets::presets), presetName);
            eqPresetsMenu.addSubMenu (cat, catMenu);
        }
        eqMenu.addSubMenu (TRANS ("Presets..."), eqPresetsMenu);

        menu.addSubMenu (TRANS ("\"Input\""), inputMenu);
        menu.addSeparator();
        menu.addSubMenu (TRANS ("\"Gate\""), gateMenu);
        menu.addSeparator();
        menu.addSubMenu (TRANS ("\"Comp\""), compMenu);
        menu.addSeparator();
        menu.addSubMenu (TRANS ("\"EQ\""), eqMenu);

        auto* self = this;
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (self),
                            [this] (int result) { handleChannelParamMenu (result); });
    }

    void handleChannelParamMenu (int result)
    {
        // Casos especiais primeiro
        if (result == 500)  // Abrir Channel Editor
        {
            showChannelEditor (*sessionPtr, *oscPtr, *playerPtr, channelIndex);
            return;
        }

        // Comp Presets (3000+)
        if (result >= 3000 && result < 3000 + CompPresets::numPresets)
        {
            const auto& preset = CompPresets::presets[result - 3000];
            applyCompPreset (preset);
            return;
        }

        // Gate Presets (2000+)
        if (result >= 2000 && result < 2000 + GatePresets::numPresets)
        {
            const auto& preset = GatePresets::presets[result - 2000];
            applyGatePreset (preset);
            return;
        }

        // EQ Presets (4000+)
        if (result >= 4000 && result < 4000 + EqPresets::numPresets)
        {
            const auto& preset = EqPresets::presets[result - 4000];
            applyEqPreset (preset);
            return;
        }

        // Parâmetros individuais
        int paramId = -1;
        ParameterEditorDialog::ParamType type = ParameterEditorDialog::ParamType::Slider;
        double currentVal = 0.0, minVal = 0.0, maxVal = 1.0;
        juce::StringArray choices;
        juce::String title;

        // Mapear menu item ID -> paramId + configuração do editor
        switch (result)
        {
            // Input
            case 100: paramId = pGain;        type = ParameterEditorDialog::ParamType::Slider; break;  // Gain
            case 101: paramId = pPhantom;     type = ParameterEditorDialog::ParamType::Toggle; break;  // Phantom 48V
            case 102: paramId = pInvert;      type = ParameterEditorDialog::ParamType::Toggle; break;  // Polarity
            case 103: paramId = pLcOn;        type = ParameterEditorDialog::ParamType::Toggle; break;  // Low Cut On

            // Gate
            case 200: paramId = pGateOn;      type = ParameterEditorDialog::ParamType::Toggle; break;
            case 201: paramId = pGateThr;     type = ParameterEditorDialog::ParamType::Slider; break;
            case 202: paramId = pGateRange;   type = ParameterEditorDialog::ParamType::Slider; break;
            case 203: paramId = pGateAtk;     type = ParameterEditorDialog::ParamType::Slider; break;
            case 204: paramId = pGateHold;    type = ParameterEditorDialog::ParamType::Slider; break;
            case 205: paramId = pGateRel;     type = ParameterEditorDialog::ParamType::Slider; break;

            // Comp
            case 300: paramId = pDynOn;       type = ParameterEditorDialog::ParamType::Toggle; break;
            case 301: paramId = pDynThr;      type = ParameterEditorDialog::ParamType::Slider; break;
            case 302: paramId = pDynRatio;    type = ParameterEditorDialog::ParamType::Combo;  break;
            case 303: paramId = pDynKnee;     type = ParameterEditorDialog::ParamType::Slider; break;
            case 304: paramId = pDynMgain;    type = ParameterEditorDialog::ParamType::Slider; break;
            case 305: paramId = pDynAtk;      type = ParameterEditorDialog::ParamType::Slider; break;
            case 306: paramId = pDynRel;      type = ParameterEditorDialog::ParamType::Slider; break;
            case 307: paramId = pDynMix;      type = ParameterEditorDialog::ParamType::Slider; break;
            case 308: paramId = pDynAuto;     type = ParameterEditorDialog::ParamType::Toggle; break;  // Auto Time

            // EQ
            case 450: paramId = pEqOn;        type = ParameterEditorDialog::ParamType::Toggle; break;
            default:
                if (result >= 410 && result <= 443)
                {
                    // EQ Band parameters: 410-413 (Band 1), 420-423 (Band 2), 430-433 (Band 3), 440-443 (Band 4)
                    const int band = (result / 10) - 41;   // 1..4
                    const int field = result % 10;         // 0=Type, 1=Freq, 2=Gain, 3=Q
                    paramId = eqParam (band - 1, field);
                    type = (field == 0) ? ParameterEditorDialog::ParamType::Combo : ParameterEditorDialog::ParamType::Slider;
                }
                break;
        }

        if (paramId < 0 || ! sessionPtr || ! oscPtr)
            return;

        // Obter definição do parâmetro e valor atual
        const auto& def = paramDef (paramId);
        currentVal = (*sessionPtr)[channelIndex].p[(size_t) paramId];
        minVal = def.lo;
        maxVal = def.hi;

        // Configurar título e escolhas para Combo
        if (type == ParameterEditorDialog::ParamType::Combo)
        {
            if (paramId == pDynRatio)
            {
                // Ratio: índice 0..11 mapeia para valores reais
                choices = { "1:1", "1.1:1", "1.3:1", "1.5:1", "2:1", "2.5:1", "3:1", "4:1", "5:1", "6:1", "8:1", "10:1" };
            }
            else if (paramId >= pEqBase) // EQ Type
            {
                choices = { "Peak", "Low Shelf", "High Shelf", "Low Pass", "High Pass" };
            }
            title = TRANS ("Editar ") + getParamDisplayName (paramId);
        }
        else if (type == ParameterEditorDialog::ParamType::Toggle)
        {
            title = TRANS ("Editar ") + getParamDisplayName (paramId);
        }
        else
        {
            title = TRANS ("Editar ") + getParamDisplayName (paramId);
        }

        // Abrir dialog
        auto* dlg = new ParameterEditorDialog (title, type, currentVal, minVal, maxVal, choices,
            [this, paramId] (double newValue)
            {
                // Enviar OSC e atualizar local
                oscPtr->sendParam (channelIndex, paramId, newValue);
                (*sessionPtr)[channelIndex].p[(size_t) paramId] = newValue;
                sessionPtr->sendChangeMessage();

                if (onParamChanged)
                    onParamChanged (channelIndex, paramId, newValue);

                if (onChannelParamSelected)
                    onChannelParamSelected (TRANS ("Canal ") + String (channelIndex + 1) + ": "
                        + getParamDisplayName (paramId) + " = " + formatParamValue (paramId, newValue));
            });

        juce::DialogWindow::LaunchOptions opts;
        opts.content = juce::OptionalScopedPointer<juce::Component> (dlg, true);
        opts.dialogTitle = title;
        opts.dialogBackgroundColour = juce::Colour (0xff2d353f);
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = true;
        opts.resizable = false;
       #if JUCE_MODAL_LOOPS_PERMITTED
        opts.runModal();
       #else
        opts.launchAsync();
       #endif
    }

    // ==================== PRESET APPLICATION ====================
    void applyCompPreset (const CompPreset& preset)
    {
        if (! sessionPtr || ! oscPtr) return;

        const std::pair<int, double> params[] = {
            { pDynOn,   preset.dynOn },
            { pDynThr,  preset.dynThr },
            { pDynRatio, preset.dynRatio },
            { pDynKnee,  preset.dynKnee },
            { pDynMgain, preset.dynMgain },
            { pDynAtk,   preset.dynAtk },
            { pDynRel,   preset.dynRel },
            { pDynMix,   preset.dynMix },
            { pDynAuto,  preset.dynAuto },
        };

        for (auto [pid, val] : params)
        {
            oscPtr->sendParam (channelIndex, pid, val);
            (*sessionPtr)[channelIndex].p[(size_t) pid] = val;
        }
        sessionPtr->sendChangeMessage();

        if (onChannelParamSelected)
            onChannelParamSelected (TRANS ("Canal ") + String (channelIndex + 1) + ": " + TRANS ("Comp Preset aplicado: ") + preset.name);
    }

    void applyGatePreset (const GatePreset& preset)
    {
        if (! sessionPtr || ! oscPtr) return;

        const std::pair<int, double> params[] = {
            { pGateOn,   preset.gateOn },
            { pGateThr,  preset.gateThr },
            { pGateRange, preset.gateRange },
            { pGateAtk,   preset.gateAtk },
            { pGateHold,  preset.gateHold },
            { pGateRel,   preset.gateRel },
        };

        for (auto [pid, val] : params)
        {
            oscPtr->sendParam (channelIndex, pid, val);
            (*sessionPtr)[channelIndex].p[(size_t) pid] = val;
        }
        sessionPtr->sendChangeMessage();

        if (onChannelParamSelected)
            onChannelParamSelected (TRANS ("Canal ") + String (channelIndex + 1) + ": " + TRANS ("Gate Preset aplicado: ") + preset.name);
    }

    void applyEqPreset (const EqPreset& preset)
    {
        if (! sessionPtr || ! oscPtr) return;

        for (int band = 0; band < 4; ++band)
        {
            oscPtr->sendParam (channelIndex, eqParam (band, eqType),  preset.bands[band].type);
            oscPtr->sendParam (channelIndex, eqParam (band, eqFreq),  preset.bands[band].freq);
            oscPtr->sendParam (channelIndex, eqParam (band, eqGain),  preset.bands[band].gain);
            oscPtr->sendParam (channelIndex, eqParam (band, eqQ),     preset.bands[band].q);

            (*sessionPtr)[channelIndex].p[(size_t) eqParam (band, eqType)] = preset.bands[band].type;
            (*sessionPtr)[channelIndex].p[(size_t) eqParam (band, eqFreq)] = preset.bands[band].freq;
            (*sessionPtr)[channelIndex].p[(size_t) eqParam (band, eqGain)] = preset.bands[band].gain;
            (*sessionPtr)[channelIndex].p[(size_t) eqParam (band, eqQ)]     = preset.bands[band].q;
        }
        sessionPtr->sendChangeMessage();

        if (onChannelParamSelected)
            onChannelParamSelected (TRANS ("Canal ") + String (channelIndex + 1) + ": " + TRANS ("EQ Preset aplicado: ") + preset.name);
    }

    juce::String getParamDisplayName (int paramId)
    {
        switch (paramId)
        {
            case pGain: return "Gain";
            case pPhantom: return "Phantom 48V";
            case pInvert: return "Polarity";
            case pLcOn: return "Low Cut";
            case pLcFreq: return "Low Cut Freq";
            case pGateOn: return "Gate On";
            case pGateThr: return "Gate Threshold";
            case pGateRange: return "Gate Range";
            case pGateAtk: return "Gate Attack";
            case pGateHold: return "Gate Hold";
            case pGateRel: return "Gate Release";
            case pDynOn: return "Comp On";
            case pDynThr: return "Comp Threshold";
            case pDynRatio: return "Comp Ratio";
            case pDynKnee: return "Comp Knee";
            case pDynMgain: return "Comp Makeup";
            case pDynAtk: return "Comp Attack";
            case pDynRel: return "Comp Release";
            case pDynMix: return "Comp Mix";
            case pEqOn: return "EQ On";
            default:
                if (paramId >= pEqBase)
                {
                    const int band = (paramId - pEqBase) / 4;
                    const int field = (paramId - pEqBase) % 4;
                    const char* fields[] = { "Type", "Freq", "Gain", "Q" };
                    return "EQ " + String (band + 1) + " " + fields[field];
                }
                return "Param " + String (paramId);
        }
    }

    juce::String formatParamValue (int paramId, double val)
    {
        const auto& def = paramDef (paramId);
        if (def.conv == Conv::Int)
            return String ((int) std::round (val));
        if (paramId == pDynRatio)
        {
            const char* ratios[] = { "1:1", "1.1:1", "1.3:1", "1.5:1", "2:1", "2.5:1", "3:1", "4:1", "5:1", "6:1", "8:1", "10:1" };
            int idx = juce::jlimit (0, 11, (int) std::round (val));
            return ratios[idx];
        }
        if (paramId >= pEqBase && (paramId - pEqBase) % 4 == 0) // EQ Type
        {
            const char* types[] = { "Peak", "Low Shelf", "High Shelf", "Low Pass", "High Pass" };
            int idx = juce::jlimit (0, 4, (int) std::round (val));
            return types[idx];
        }
        return String (val, 1);
    }

    void paint (Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (selected ? Colour (0xff2f3d48) : Colour (0xff222830));
        g.fillRoundedRectangle (b, 4.0f);
        g.setColour (Colour (0xff2c353f));
        g.drawRoundedRectangle (b, 4.0f, 1.0f);

        if (selected)
        {
            g.setColour (Colour (0xffffc540));
            g.drawHorizontalLine (roundToInt (b.getY()), b.getX(), b.getRight());
            g.drawHorizontalLine (roundToInt (b.getBottom() - 1.0f), b.getX(), b.getRight());
        }

        // Fader customizado: barra colorida do início ao fim (bottom -> valor atual)
        const auto fb = fader.getBounds().toFloat();
        if (! fb.isEmpty())
        {
            const float cx = fb.getCentreX();
            const float trackW = 16.0f;
            const float trackX = cx - trackW / 2.0f;
            const float trackTop = fb.getY() + 4.0f;
            const float trackBottom = fb.getBottom() - 28.0f;
            const float trackH = trackBottom - trackTop;

            const Colour chCol = channelColour;

            // Trilho de fundo
            g.setColour (chCol.withAlpha (0.18f));
            g.fillRoundedRectangle (Rectangle<float> (trackX, trackTop, trackW, trackH), 8.0f);

            // Parte preenchida
            const float val = (float) fader.getValue();
            const float fillY = trackBottom - val * trackH;
            const float fillH = trackBottom - fillY;

            if (fillH > 2.0f)
            {
                g.setColour (chCol.withAlpha (0.9f));
                g.fillRoundedRectangle (Rectangle<float> (trackX + 1.0f, fillY, trackW - 2.0f, fillH), 7.0f);
                g.setColour (chCol.brighter (0.4f).withAlpha (0.5f));
                g.fillRoundedRectangle (Rectangle<float> (trackX + 2.0f, fillY, trackW - 4.0f, 4.0f), 3.0f);
            }

            // ---- VU meter de entrada (a esquerda do fader) ----
            if (playerPtr != nullptr && channelIndex >= 0)
            {
                const float meterW = 8.0f;
                const float meterX = trackX - 16.0f;

                g.setColour (Colour (0xff0c1014));
                g.fillRoundedRectangle (Rectangle<float> (meterX, trackTop, meterW, trackH), 2.5f);

                const float levelDb = playerPtr->getInputLevelDb (channelIndex);
                const float peakDb = juce::Decibels::gainToDecibels (playerPtr->getInputPeak (channelIndex), -90.0f);
                const float floorDb = -60.0f;
                const float ceilDb  = 6.0f;

                auto dbToY = [&] (float level)
                {
                    const float t = juce::jlimit (0.0f, 1.0f, (level - floorDb) / (ceilDb - floorDb));
                    return trackBottom - t * trackH;
                };

                if (levelDb > floorDb)
                {
                    const float fillTop = dbToY (levelDb);
                    const float meterFillH = trackBottom - fillTop;

                    juce::Graphics::ScopedSaveState savedState (g);
                    g.reduceClipRegion (Rectangle<float> (meterX, fillTop, meterW, meterFillH).toNearestInt());

                    const float yGreen  = dbToY (-12.0f);   // verde abaixo de -12 dB
                    const float yYellow = dbToY (-3.0f);    // amarelo -12..-3
                    const float yRed    = trackTop;         // vermelho acima de -3

                    g.setColour (Colour (0xff22c55e));
                    g.fillRect (Rectangle<float> (meterX, yGreen, meterW, trackBottom - yGreen));
                    g.setColour (Colour (0xffeab308));
                    g.fillRect (Rectangle<float> (meterX, yYellow, meterW, yGreen - yYellow));
                    g.setColour (Colour (0xffef4444));
                    g.fillRect (Rectangle<float> (meterX, yRed, meterW, yYellow - yRed));
                }

                // pico
                if (peakDb > floorDb)
                {
                    const float py = dbToY (peakDb);
                    g.setColour (Colours::white.withAlpha (0.85f));
                    g.drawHorizontalLine (roundToInt (py), meterX, meterX + meterW);
                }

                g.setColour (Colour (0xff2c353f));
                g.drawRoundedRectangle (Rectangle<float> (meterX, trackTop, meterW, trackH), 2.5f, 1.0f);
            }

            // Marcas laterais (direita)
            g.setColour (Colour (0xff8fa0ad));
            g.setFont (Font (8.0f));
            for (float f : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
            {
                const float y = trackBottom - f * trackH;
                g.drawHorizontalLine (roundToInt (y), trackX + trackW + 4.0f, trackX + trackW + 14.0f);
            }

            // 0 dB
            const float unityY = trackBottom - 0.75f * trackH;
            g.setColour (Colour (0xffffc540));
            g.drawHorizontalLine (roundToInt (unityY), trackX - 16.0f, trackX + trackW + 16.0f);
            g.drawText ("0", Rectangle<float> (trackX + trackW + 3.0f, unityY - 6.0f, 18.0f, 10.0f),
                        Justification::centredLeft);
            g.drawText ("-inf", Rectangle<float> (trackX + trackW + 3.0f, trackBottom - 10.0f, 26.0f, 10.0f),
                        Justification::centredLeft);
        }

        g.setColour (Colour (0xff2c353f));
        g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (3);
        number.setBounds (r.removeFromTop (18));
        pluginBtn.setBounds (r.removeFromTop (20));
        pluginBtn2.setBounds (r.removeFromTop (18));
        pluginBtn3.setBounds (r.removeFromTop (18));
        pluginBtn4.setBounds (r.removeFromTop (18));
        pluginBtn5.setBounds (r.removeFromTop (18));
        r.removeFromTop (5);
        mute.setBounds (r.removeFromTop (24).reduced (4, 0));
        r.removeFromTop (5);
        src.setBounds (r.removeFromBottom (18));
        db.setBounds (r.removeFromBottom (18));
        r.removeFromTop (4);

        // Fader mono (usa toda a largura)
        fader.setBounds (r.withHeight (juce::jmax (0, r.getHeight () - 8)));

        // nome realocado para abaixo do fader
        name.setBounds (r.removeFromBottom (22));
    }
};

//==============================================================================
class MixerPanel : public Component, private ChangeListener, private Timer
{
public:
    std::function<void (const String&)> onIpChosen;
    std::function<void (int ch, int slot)> onPluginSlotClicked;
    std::function<void (int ch, int slot)> onPluginRightClicked;

    MixerPanel (Session& s, MR18Osc& o, Player& p) : session (s), osc (o), player (p)
    {
        // 16 canais mono (1..16)
        constexpr int kNumDisplayStrips = 16;

        for (int i = 0; i < kNumDisplayStrips; ++i)
        {
            auto* st = strips.add (new MixerStrip());

            // Canais mono 1..16
            st->number.setText (String (i + 1), dontSendNotification);
            st->channelIndex = i;

            st->onSelect = [this, i]
            {
                session.selected = i;
                session.sendChangeMessage();
            };

            // Renomear
            st->name.onTextChange = [this, i, st]
            {
                session[i].name = st->name.getText();
                osc.sendName (i, session[i].name);
                session.sendChangeMessage();
            };

            st->mute.onClick = [this, i, st]
            {
                session[i].muted = st->mute.getToggleState();
                osc.sendMute (i, session[i].muted);
                session.sendChangeMessage();
            };

            st->pluginBtn.onClick  = [this, i] { if (onPluginSlotClicked) onPluginSlotClicked (i, 0); };
            st->pluginBtn2.onClick = [this, i] { if (onPluginSlotClicked) onPluginSlotClicked (i, 1); };
            st->pluginBtn3.onClick = [this, i] { if (onPluginSlotClicked) onPluginSlotClicked (i, 2); };
            st->pluginBtn4.onClick = [this, i] { if (onPluginSlotClicked) onPluginSlotClicked (i, 3); };
            st->pluginBtn5.onClick = [this, i] { if (onPluginSlotClicked) onPluginSlotClicked (i, 4); };

            st->onPluginRightClick = [this, i] (int slot)
            {
                if (onPluginRightClicked) onPluginRightClicked (i, slot);
            };

            st->fader.onValueChange = [this, i, st]
            {
                session[i].fader = (float) st->fader.getValue();
                osc.sendFader (i, session[i].fader);
                session.sendChangeMessage();
            };

            // Callback para menu de parâmetros do canal (botão direito)
            st->onChannelParamSelected = [this] (const String& msg)
            {
                statusLabel.setText (msg, dontSendNotification);
            };

            // Referências para o dialog de parâmetros
            st->sessionPtr = &session;
            st->oscPtr = &osc;
            st->playerPtr = &player;

            addAndMakeVisible (st);
        }

        ipEditor.setTextToShowWhenEmpty (TRANS ("IP da mesa (ex.: 192.168.1.50)"), Colours::grey);
        addAndMakeVisible (ipEditor);

        connectButton.onClick = [this] { conectar(); };
        addAndMakeVisible (connectButton);

        statusLabel.setFont (Font (13.0f));
        addAndMakeVisible (statusLabel);

        logLabel.setFont (Font (11.0f));
        logLabel.setColour (Label::textColourId, Colours::grey);
        addAndMakeVisible (logLabel);

        osc.onLog = [this] (const String& text) { logLabel.setText (text, dontSendNotification); };

        session.addChangeListener (this);
        changeListenerCallback (nullptr);

        startTimerHz (30);   // VU meters
    }

    ~MixerPanel() override
    {
        stopTimer();
        osc.onLog = nullptr;
        session.removeChangeListener (this);
    }

    void timerCallback() override
    {
        for (auto* st : strips)
            if (st->isShowing())
                st->repaint();
    }

    void setIp (const String& ip) { ipEditor.setText (ip, dontSendNotification); }

    // Usado também para conectar automaticamente ao abrir o app
    void conectar()
    {
        auto ip = ipEditor.getText().trim();

        if (ip.isEmpty())
        {
            statusLabel.setText (TRANS ("Digite o IP da mesa."), dontSendNotification);
            return;
        }

        if (onIpChosen)
            onIpChosen (ip);

        if (! osc.connect (ip))
            statusLabel.setText (TRANS ("Não foi possível abrir a conexão de rede."), dontSendNotification);
    }

    void paint (Graphics& g) override { g.fillAll (Colour (0xff191e23)); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        ipEditor.setVisible (false);
        connectButton.setVisible (false);
        statusLabel.setVisible (false);

        constexpr int kNumDisplayStrips = 16;
        const int stripW = r.getWidth() / kNumDisplayStrips;

        for (int i = 0; i < kNumDisplayStrips; ++i)
            strips[i]->setBounds (r.removeFromLeft (stripW));
    }

private:
    // Conversão do fader da X Air (0..1) para dB
    static String faderToDb (float f)
    {
        if (f <= 0.0f)
            return "-inf";

        const float db = f >= 0.5f    ? f * 40.0f - 30.0f
                       : f >= 0.25f   ? f * 80.0f - 50.0f
                       : f >= 0.0625f ? f * 160.0f - 70.0f
                                      : f * 480.0f - 90.0f;

        return String (db, 1);
    }

    void changeListenerCallback (ChangeBroadcaster*) override
    {
        constexpr int kNumDisplayStrips = 16;

        for (int i = 0; i < kNumDisplayStrips; ++i)
        {
            auto* st = strips[i];
            auto& c = session[i];

            if (! st->name.hasKeyboardFocus (true) && st->name.getText() != c.name)
                st->name.setText (c.name, dontSendNotification);

            st->mute.setToggleState (c.muted, dontSendNotification);

            if (! st->fader.isMouseButtonDown())
                st->fader.setValue (c.fader, dontSendNotification);

            st->db.setText (faderToDb (c.fader), dontSendNotification);
            st->db.setColour (Label::textColourId, Colours::white);
            st->src.setText (c.usb ? "USB" : "ANL", dontSendNotification);
            st->src.setColour (Label::textColourId, Colours::white);
            st->src.setColour (Label::backgroundColourId,
                                 c.usb ? Colour (0xff1597b7) : Colour (0xff8a6d2f));

            TextButton* slotButtons[] = { &st->pluginBtn, &st->pluginBtn2, &st->pluginBtn3, &st->pluginBtn4, &st->pluginBtn5 };
            for (int s = 0; s < 5; ++s)
                slotButtons[s]->setButtonText (s < c.chain.size() ? c.chain[s].name : String());

            st->channelIndex = i;
            st->channelColour = MixerStrip::xairColor (c.color);

            const Colour chCol = st->channelColour;
            const float brightness = chCol.getFloatRed() * 0.299f + chCol.getFloatGreen() * 0.587f + chCol.getFloatBlue() * 0.114f;
            const Colour textCol = brightness > 0.5f ? Colours::black : Colours::white;
            st->name.setColour (TextEditor::backgroundColourId, chCol.withAlpha (0.9f));
            st->name.setColour (TextEditor::textColourId, textCol);
            st->name.setColour (TextEditor::highlightColourId, chCol.brighter (0.3f).withAlpha (0.5f));
            st->name.setColour (TextEditor::highlightedTextColourId, textCol);
            st->name.setColour (TextEditor::outlineColourId, chCol.darker (0.5f));
            st->name.setColour (TextEditor::focusedOutlineColourId, Colour (0xffffc540));

            const bool sel = (session.selected == i);
            if (st->selected != sel)
            {
                st->selected = sel;
                st->repaint();
            }
        }

        String text;

        if (session.oscConnected)
            text = TRANS ("Conectada à MR18 pela rede");
        else if (osc.isActive())
            text = osc.hasTimedOut() ? TRANS ("Sem resposta: confira o IP e se este Mac está na mesma rede da mesa")
                                     : TRANS ("Procurando a mesa...");
        else
            text = TRANS ("Desconectado (os controles abaixo não afetam a mesa)");

        statusLabel.setText (text, dontSendNotification);
    }

    Session& session;
    MR18Osc& osc;
    Player& player;
    OwnedArray<MixerStrip> strips;
    TextEditor ipEditor;
    TextButton connectButton { TRANS ("Conectar") };
    Label statusLabel, logLabel;
};
