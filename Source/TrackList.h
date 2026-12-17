#pragma once

#include "Utf8Trans.h"
#include "Session.h"
#include "MR18Osc.h"
#include "MidiRouter.h"
#include "MidiSendEditor.h"
#include "MixerTheme.h"

// Uma linha da lista: número, nome, armar, mute, solo, entrada, saída e forma de onda.
class TrackRow : public Component, private ChangeListener
{
public:
    TrackRow (Session& s, MR18Osc& o, int idx, AudioFormatManager& fm, AudioThumbnailCache& cache,
              MidiRouter* midiRouterIn = nullptr, MidiLearnHub* midiLearnHubIn = nullptr)
        : session (s), osc (o), index (idx), thumb (512, fm, cache),
          midiRouter (midiRouterIn), midiLearnHub (midiLearnHubIn)
    {
        thumb.addChangeListener (this);

        nameEditor.setText (session.trackDefs[(size_t) index].name, dontSendNotification);
        nameEditor.setJustification (Justification::centredLeft);
        addAndMakeVisible (nameEditor);

        reloadTake();

        arm.setClickingTogglesState (true);
        arm.setToggleState (session.trackDefs[(size_t) index].armed, dontSendNotification);
        arm.setColour (TextButton::buttonOnColourId, Colour (0xffa33a2f));
        arm.onClick = [this]
        {
            session.trackDefs[(size_t) index].armed = arm.getToggleState();
            session.sendChangeMessage();
        };
        addAndMakeVisible (arm);

        mute.setClickingTogglesState (true);
        mute.setColour (TextButton::buttonOnColourId, Colour (0xffe02020));
        mute.setColour (TextButton::buttonColourId,   Colour (0xff5a1f1f));
        mute.setToggleState (session.trackDefs[(size_t) index].muted, dontSendNotification);
        mute.onClick = [this]
        {
            auto& d = session.trackDefs[(size_t) index];
            d.muted = mute.getToggleState();
            session.sendChangeMessage();

            if (d.inputChannel >= 0)
                osc.sendMute (d.inputChannel, d.muted);
        };
        addAndMakeVisible (mute);

        solo.setClickingTogglesState (true);
        solo.setColour (TextButton::buttonOnColourId, Colour (0xffba7517));
        solo.setToggleState (session.trackDefs[(size_t) index].solo, dontSendNotification);
        solo.onClick = [this] { session.trackDefs[(size_t) index].solo = solo.getToggleState(); session.sendChangeMessage(); };
        addAndMakeVisible (solo);

        // Entrada: id 1 = OFF; ids 2..19 = Entrada 1..18
        inBox.addItem ("OFF", 1);
        for (int i = 1; i <= kNumChannels; ++i)
            inBox.addItem ("Entrada " + String (i), i + 1);
        inBox.setSelectedId (session.trackDefs[(size_t) index].inputChannel < 0
                                 ? 1
                                 : session.trackDefs[(size_t) index].inputChannel + 2,
                             dontSendNotification);
        inBox.onChange = [this]
        {
            const int id = inBox.getSelectedId();
            session.trackDefs[(size_t) index].inputChannel = (id <= 1) ? Session::TrackDef::kInputOff : id - 2;
            inBox.setTooltip (inBox.getText());
            session.sendChangeMessage();
        };
        inBox.setTooltip (inBox.getText());
        addAndMakeVisible (inBox);

        // Saída: id 1 = OFF; id 2 = L/R master; ids 3..20 = USB 1..18
        outBox.addItem ("OFF", 1);
        outBox.addItem ("L/R master", 2);
        for (int i = 1; i <= kNumChannels; ++i)
            outBox.addItem ("USB " + String (i), i + 2);
        {
            auto& d = session.trackDefs[(size_t) index];
            const int sel = d.outputChannel == Session::TrackDef::kOutputOff   ? 1
                          : d.outputChannel == Session::TrackDef::kOutputMaster ? 2
                          : d.outputChannel + 3;
            outBox.setSelectedId (sel, dontSendNotification);
        }
        outBox.onChange = [this]
        {
            const int id = outBox.getSelectedId();
            session.trackDefs[(size_t) index].outputChannel =
                id <= 1 ? Session::TrackDef::kOutputOff
                        : (id == 2 ? Session::TrackDef::kOutputMaster : id - 3);
            session.sendChangeMessage();
        };
        // A saída não cabe na linha compacta: fica no menu de contexto (botão direito).

        removeButton.setButtonText (TRANS ("×"));
        removeButton.setColour (TextButton::buttonColourId, Colour (0xff5a1f1f));
        removeButton.onClick = [this]
        {
            if (onRemoveTrack) onRemoveTrack (this);
        };
        addAndMakeVisible (removeButton);
    }

    ~TrackRow() override { thumb.removeChangeListener (this); }

    void reloadTake()
    {
        auto f = session.trackDefs[(size_t) index].takeFile;

        if (f.existsAsFile())
            thumb.setSource (new FileInputSource (f));
        else
            thumb.clear();

        repaint();
    }

    void syncFromSession()
    {
        arm.setToggleState (session.trackDefs[(size_t) index].armed, dontSendNotification);
        mute.setToggleState (session.trackDefs[(size_t) index].muted, dontSendNotification);
        solo.setToggleState (session.trackDefs[(size_t) index].solo, dontSendNotification);
        {
            auto& d = session.trackDefs[(size_t) index];
            inBox.setSelectedId (d.inputChannel < 0 ? 1 : d.inputChannel + 2, dontSendNotification);
            inBox.setTooltip (inBox.getText());

            const int sel = d.outputChannel == Session::TrackDef::kOutputOff   ? 1
                          : d.outputChannel == Session::TrackDef::kOutputMaster ? 2
                          : d.outputChannel + 3;
            outBox.setSelectedId (sel, dontSendNotification);
        }
        nameEditor.setText (session.trackDefs[(size_t) index].name, dontSendNotification);
        repaint();
    }

    void resized() override
    {
        // Linha compacta: número | nome (flexível) | R M S | INPUT | ×
        // (a saída fica no menu de contexto do botão direito e no cabeçalho do arranjo)
        const int btnW = 20;
        const int inW = juce::jlimit (66, 104, getWidth() / 3);
        const int removeW = 16;

        int x = 20;
        int right = getWidth() - removeW - 2;

        removeButton.setBounds (right, 2, removeW, getHeight() - 4);
        right -= 4 + inW;
        inBox.setBounds (right, 2, inW, getHeight() - 4);
        right -= 4 + btnW;
        solo.setBounds (right, 2, btnW, getHeight() - 4);
        right -= 2 + btnW;
        mute.setBounds (right, 2, btnW, getHeight() - 4);
        right -= 2 + btnW;
        arm.setBounds (right, 2, btnW, getHeight() - 4);
        right -= 6;

        nameEditor.setBounds (x, 2, juce::jmax (40, right - x), getHeight() - 4);
    }

    void showOutputMenu()
    {
        juce::PopupMenu menu;
        auto& d = session.trackDefs[(size_t) index];
        juce::PopupMenu outMenu;

        outMenu.addItem (1, "OFF", true, d.outputChannel == Session::TrackDef::kOutputOff);
        outMenu.addItem (2, "L/R master", true, d.outputChannel == Session::TrackDef::kOutputMaster);

        for (int i = 1; i <= kNumChannels; ++i)
            outMenu.addItem (i + 2, "USB " + String (i), true, d.outputChannel == i - 1);

        menu.addSubMenu(TRANS ("Saída") + ": " + outBox.getText(), outMenu);

        juce::Component::SafePointer<TrackRow> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                            [safe] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;

                                safe->outBox.setSelectedId (result, juce::sendNotificationSync);
                            });
    }

    void mouseDown (const MouseEvent& event) override
    {
        session.selected = index;
        session.sendChangeMessage();

        // Menu de contexto: botão direito em trilha MIDI abre editor de mensagens de envio;
        // nas demais, escolhe a saída da faixa.
        if (event.mods.isRightButtonDown() && isPositiveAndBelow (index, (int) session.trackDefs.size()))
        {
            const auto& d = session.trackDefs[(size_t) index];

            if (d.isMidi && midiRouter != nullptr)
                openMidiSendEditor();
            else
                showOutputMenu();
        }
    }

    void openMidiSendEditor()
    {
        if (! isPositiveAndBelow (index, (int) session.trackDefs.size()))
            return;

        auto& d = session.trackDefs[(size_t) index];
        if (d.midiOutputId.isEmpty())
            return;

        juce::Component::SafePointer<TrackRow> safeThis (this);
        const int idx = index;

        (void) new MidiSendEditorWindow (*midiRouter, d.midiOutputId, d.midiChannel,
                                         d.midiSendMessages,
                                         [safeThis, idx] (const std::vector<Project::MidiEvent>& updated)
                                         {
                                             if (safeThis == nullptr
                                                 || ! isPositiveAndBelow (idx, (int) safeThis->session.trackDefs.size()))
                                                 return;

                                             safeThis->session.trackDefs[(size_t) idx].midiSendMessages = updated;
                                             safeThis->session.sendChangeMessage();
                                         },
                                         this, 0.0, midiLearnHub);
    }

    void paint (Graphics& g) override
    {
        const bool selected = (session.selected == index);
        const bool recArmed = session.recording && session.trackDefs[(size_t) index].armed;
        const int h = getHeight();

        g.fillAll (recArmed ? juce::Colour (0xff3a2026)
                            : (selected ? MixerTheme::interactive : MixerTheme::surface));
        g.setColour (MixerTheme::borderSubtle);
        g.drawHorizontalLine (h - 1, 0.0f, (float) getWidth());

        // cor/identificador da faixa
        g.setColour (colourFor (index));
        g.fillRect (0, 4, 4, h - 8);

        g.setFont (MixerTheme::monoFont (11.0f));
        g.setColour (selected ? MixerTheme::textPrimary : MixerTheme::textTertiary);
        g.drawText (String (index + 1), 0, 0, 19, h, Justification::centredRight);
    }

private:
    static Colour colourFor (int i)
    {
        static const uint32 c[6] = { 0xffd85a30, 0xffd4537e, 0xff7f77dd, 0xff1d9e75, 0xffba7517, 0xff378add };
        return Colour (c[i % 6]);
    }

    void changeListenerCallback (ChangeBroadcaster*) override { repaint(); }

    Session& session;
    MR18Osc& osc;
    int index;
    AudioThumbnail thumb;
    MidiRouter* midiRouter = nullptr;   // opcional: só para trilhas MIDI com saída
    MidiLearnHub* midiLearnHub = nullptr;   // opcional: MIDI Learn do editor de mensagens
    TextEditor nameEditor;
    ComboBox inBox, outBox;
    TextButton arm { "R" }, mute { "M" }, solo { "S" }, removeButton { "×" };

public:
    std::function<void (TrackRow*)> onRemoveTrack;

    static constexpr int numW = 20;
};

//==============================================================================
// A lista completa, com rolagem e botão para adicionar faixas.
class TrackList : public Component, private ChangeListener
{
public:
    static constexpr int rowH = 28;

    std::function<void (const File&)> onTakeLoaded;
    File browseStartFolder;

    explicit TrackList (Session& s, MR18Osc& o, MidiRouter* midiRouterIn = nullptr,
                        MidiLearnHub* midiLearnHubIn = nullptr)
        : session (s), osc (o), cache (32), midiRouter (midiRouterIn), midiLearnHub (midiLearnHubIn)
    {
        formatManager.registerBasicFormats();

        if (session.trackDefs.empty())
        {
            for (int i = 0; i < 8; ++i)
            {
                session.addTrackDef ("Faixa " + String (i + 1), i, i);
                session.trackDefs[(size_t) i].armed = true;
            }
        }

        rebuildRows();

        viewport.setViewedComponent (&content, false);
        viewport.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport);

        openButton.onClick = [this] { chooseFolder(); };
        addAndMakeVisible (openButton);

        addTrackButton.onClick = [this]
        {
            session.addTrackDef ("Faixa " + String (session.trackDefs.size() + 1),
                                 session.trackDefs.size() % kNumChannels,
                                 session.trackDefs.size() % kNumChannels);
            rebuildRows();
        };
        addAndMakeVisible (addTrackButton);

        title.setText (TRANS ("Faixas"), dontSendNotification);
        title.setFont (Font (15.0f));
        addAndMakeVisible (title);

        session.addChangeListener (this);
    }

    ~TrackList() override { session.removeChangeListener (this); }

    void loadTakeFolder (const File& folder)
    {
        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            auto& d = session.trackDefs[i];
            const String fileName = d.takeFileName ((int) i);

            if (fileName.isEmpty())
                continue;   // entrada OFF: mantém o take atual

            auto f = folder.getChildFile (fileName);
            d.takeFile = f.existsAsFile() ? f : File();
        }

        session.lastTakeFolder = folder;
        session.sendChangeMessage();

        if (onTakeLoaded)
            onTakeLoaded (folder);
    }

    void rebuildRows()
    {
        content.removeAllChildren();
        rows.clear();

        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            auto* r = new TrackRow (session, osc, (int) i, formatManager, cache, midiRouter, midiLearnHub);
            r->onRemoveTrack = [this] (TrackRow* rowToRemove)
            {
                int idxToRemove = -1;
                for (int j = 0; j < rows.size(); ++j)
                {
                    if (rows[j] == rowToRemove)
                    {
                        idxToRemove = j;
                        break;
                    }
                }
                if (idxToRemove >= 0)
                    session.removeTrackDef (idxToRemove);
            };
            rows.add (r);
            content.addAndMakeVisible (r);
        }

        performLayout();
    }

    void paint (Graphics& g) override { g.fillAll (Colour (0xff323e44)); }

    void resized() override
    {
        auto r = getLocalBounds();
        auto top = r.removeFromTop (32).reduced (6, 3);
        openButton.setBounds (top.removeFromRight (190));
        addTrackButton.setBounds (top.removeFromRight (130));
        title.setBounds (top);
        viewport.setBounds (r);

        performLayout();
    }

private:
    void performLayout()
    {
        int y = 0;
        int w = viewport.getWidth();
        if (w <= 0) w = getWidth();
        if (w <= 0) w = 800;

        for (auto* row : rows)
        {
            row->setBounds (0, y, w, rowH);
            y += rowH;
        }

        content.setSize (w, y);
    }

    void chooseFolder()
    {
        chooser = std::make_unique<FileChooser> (TRANS ("Escolha a pasta da gravação"), browseStartFolder);

        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                              [this] (const FileChooser& fc)
                              {
                                  auto f = fc.getResult();
                                  if (f.isDirectory())
                                      loadTakeFolder (f);
                              });
    }

    void changeListenerCallback (ChangeBroadcaster*) override
    {
        if (rows.size() != (int) session.trackDefs.size())
        {
            rebuildRows();
            for (auto* r : rows)
                r->reloadTake();
        }
        else
        {
            for (auto* r : rows)
            {
                r->syncFromSession();
                r->reloadTake();
            }
        }
    }

    Session& session;
    MR18Osc& osc;
    AudioFormatManager formatManager;
    AudioThumbnailCache cache;
    MidiRouter* midiRouter = nullptr;
    MidiLearnHub* midiLearnHub = nullptr;
    OwnedArray<TrackRow> rows;
    Component content;
    Viewport viewport;
    TextButton openButton { TRANS ("Abrir gravação...") };
    TextButton addTrackButton { "+" };
    Label title;
    std::unique_ptr<FileChooser> chooser;
};
