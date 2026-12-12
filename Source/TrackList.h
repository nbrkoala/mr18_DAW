#pragma once

#include "Utf8Trans.h"
#include "Session.h"
#include "MR18Osc.h"
#include "MidiRouter.h"
#include "MidiSendEditor.h"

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
            session.sendChangeMessage();
        };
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
        addAndMakeVisible (outBox);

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
        int x = numW;
        nameEditor.setBounds (x, 3, nameW - 6, getHeight() - 6);
        x += nameW;
        arm.setBounds (x, 4, 22, getHeight() - 8); x += 26;
        inBox.setBounds (x, 3, 88, getHeight() - 6); x += 90;
        mute.setBounds (x, 4, 22, getHeight() - 8); x += 26;
        solo.setBounds (x, 4, 22, getHeight() - 8); x += 26;
        outBox.setBounds (x, 3, 90, getHeight() - 6); x += 92;
        removeButton.setBounds (getWidth() - 26, 3, 22, getHeight() - 6);
    }

    void mouseDown (const MouseEvent& event) override
    {
        session.selected = index;
        session.sendChangeMessage();

        // Menu de contexto: botão direito em trilha MIDI abre editor de mensagens de envio.
        if (event.mods.isRightButtonDown()
            && isPositiveAndBelow (index, (int) session.trackDefs.size())
            && session.trackDefs[(size_t) index].isMidi
            && midiRouter != nullptr)
        {
            openMidiSendEditor();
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
        const int h = getHeight();

        g.fillAll (selected ? Colour (0xff3d4f58) : Colour (0xff323e44));
        g.setColour (Colour (0xff2b363b));
        g.drawHorizontalLine (h - 1, 0.0f, (float) getWidth());

        g.setColour (colourFor (index));
        g.fillRect (0, 4, 4, h - 8);

        g.setFont (13.0f);
        g.setColour (Colours::grey);
        g.drawText (String (index + 1), 0, 0, numW - 2, h, Justification::centredRight);

        String status;
        Colour statusColour = Colours::grey;

        if (session.recording && session.trackDefs[(size_t) index].armed)
        {
            status = TRANS ("gravando");
            statusColour = Colour (0xfff09595);
        }
        else if (thumb.getTotalLength() > 0.0)
        {
            const int secs = (int) thumb.getTotalLength();
            status = String (secs / 60) + ":" + String (secs % 60).paddedLeft ('0', 2);
            statusColour = Colours::white;
        }
        else
        {
            status = TRANS ("vazio");
        }

        g.setColour (statusColour);
        g.drawText (status, statusX, 0, 60, h, Justification::centredLeft);

        // Indicador de mensagens MIDI de envio configuradas.
        auto& d = session.trackDefs[(size_t) index];
        if (d.isMidi && ! d.midiSendMessages.empty())
        {
            g.setColour (Colour (0xffba7517));
            g.setFont (Font (11.0f, Font::bold));
            g.drawText ("MIDI ×" + String (d.midiSendMessages.size()),
                        statusX + 62, 0, 60, h, Justification::centredLeft);
        }

        auto wave = Rectangle<int> (waveX, 3, getWidth() - waveX - 30, h - 6);
        g.setColour (Colour (0xff2a343a));
        g.fillRect (wave);

        if (session.recording && session.trackDefs[(size_t) index].armed)
        {
            g.setColour (Colour (0xfff09595));
            g.drawText (TRANS ("gravando..."), wave.reduced (8, 0), Justification::centredLeft);
        }
        else if (thumb.getTotalLength() > 0.0)
        {
            g.setColour (Colour (0xff6fb3d9));
            thumb.drawChannel (g, wave, 0.0, thumb.getTotalLength(), 0, 1.0f);
        }
        else
        {
            g.setColour (Colour (0xff8a979d));
            g.drawText (session.trackDefs[(size_t) index].armed ? TRANS ("pronto") : TRANS ("desarmado"),
                        wave.reduced (8, 0), Justification::centredLeft);
        }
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

    static constexpr int numW = 28, nameW = 140;
    static constexpr int armX = numW + 10 + nameW + 4;
    static constexpr int muteX = armX + 26;
    static constexpr int soloX = muteX + 26;
    static constexpr int outX = soloX + 28;
    static constexpr int statusX = outX + 94;
    static constexpr int waveX = statusX + 64;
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
