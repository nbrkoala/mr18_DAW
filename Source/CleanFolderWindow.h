#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <utility>

// ============================================================================
// Janela "Limpar Pasta" (extraída de Main.cpp): lista arquivos não usados na
// timeline; todos selecionados por padrão; apaga para a Lixeira do macOS.
// O wiring de abertura fica no Main.cpp via WindowWiring.
// ============================================================================

class CleanFolderComponent : public juce::Component, public juce::ListBoxModel
{
public:
    CleanFolderComponent (juce::File projectRoot, juce::Array<juce::File> unusedFiles)
        : root (std::move (projectRoot)), files (std::move (unusedFiles))
    {
        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (24);
        list.setMultipleSelectionEnabled (true);
        list.setOutlineThickness (1);

        addAndMakeVisible (cancelButton);
        cancelButton.setButtonText (juce::String::fromUTF8 ("Cancelar"));
        cancelButton.onClick = [this] { closeDialog(); };

        addAndMakeVisible (deleteButton);
        deleteButton.setButtonText (juce::String::fromUTF8 ("Apagar"));
        deleteButton.onClick = [this] { deleteSelectedToTrash(); };

        addAndMakeVisible (statusLabel);
        statusLabel.setFont (juce::Font (11.0f));
        statusLabel.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.75f));
        statusLabel.setText (juce::String ((int) files.size()) + juce::String::fromUTF8 (" item(ns) não usado(s) na timeline"),
                             juce::dontSendNotification);

        list.updateContent();

        // Todos selecionados por padrão.
        for (int i = 0; i < getNumRows(); ++i)
            list.selectRow (i, false, false);
    }

    int getNumRows() override { return files.size(); }

    void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override
    {
        if (rowNumber < 0 || rowNumber >= files.size()) return;

        const auto& f = files[rowNumber];
        juce::String display = root.isDirectory() ? f.getRelativePathFrom (root) : f.getFullPathName();
        if (f.isDirectory())
            display << "/";   // pasta órfã (não pertence a nenhuma região)

        g.fillAll (rowIsSelected ? juce::Colour (0xff2d4150)
                                 : ((rowNumber % 2 == 0) ? juce::Colour (0xff1f262b) : juce::Colour (0xff232b31)));
        g.setColour (juce::Colours::white);
        g.setFont (juce::Font (12.0f));
        g.drawText (display, 6, 0, width - 12, height, juce::Justification::centredLeft, true);
    }

    void listBoxItemClicked (int, const juce::MouseEvent&) override { list.repaint(); }
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override { list.repaint(); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        statusLabel.setBounds (r.removeFromBottom (18));
        auto buttons = r.removeFromBottom (34);
        r.removeFromBottom (6);
        list.setBounds (r);

        const int w = (buttons.getWidth() - 8) / 2;
        cancelButton.setBounds (buttons.removeFromLeft (w));
        buttons.removeFromLeft (8);
        deleteButton.setBounds (buttons.removeFromLeft (w));
    }

    std::function<void()> onMovedToTrash;

private:
    void closeDialog()
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);
        else if (auto* parent = getParentComponent())
            parent->removeChildComponent (this);
    }

    void deleteSelectedToTrash()
    {
        int moved = 0, failed = 0;
        juce::Array<juce::File> remaining;

        // root válido: nunca apaga a própria pasta do projeto.
        auto allowed = [this] (const juce::File& f)
        {
            if (f == root) return false;
            return ! root.isDirectory() || f.isAChildOf (root);
        };

        for (int i = 0; i < files.size(); ++i)
        {
            if (! list.isRowSelected (i))
            {
                remaining.add (files[i]);
                continue;
            }

            if (allowed (files[i]) && files[i].moveToTrash())   // Lixeira do macOS, não apaga definitivo
                ++moved;
            else
            {
                ++failed;
                remaining.add (files[i]);
            }
        }

        files = remaining;

        if (moved > 0 && onMovedToTrash)
            onMovedToTrash();

        statusLabel.setText (juce::String (moved) + juce::String::fromUTF8 (" movido(s) para a Lixeira")
                                 + (failed > 0 ? juce::String::fromUTF8 ("; ") + juce::String (failed)
                                                     + juce::String::fromUTF8 (" falhou(aram)")
                                              : juce::String()),
                             juce::dontSendNotification);

        list.updateContent();

        // Mantém todos os restantes selecionados por padrão.
        for (int i = 0; i < getNumRows(); ++i)
            list.selectRow (i, false, false);
    }

    juce::File root;
    juce::Array<juce::File> files;
    juce::ListBox list;
    juce::Label statusLabel;
    juce::TextButton cancelButton, deleteButton;
};
