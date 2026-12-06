// Renders the editor to PNG files without a host, in a few layouts:
//   silt_snapshot <output-directory>
#include "../Source/PluginEditor.h"

static void shoot (SiltProcessor& proc, const juce::File& file, float pixelScale = 2.0f)
{
    std::unique_ptr<juce::AudioProcessorEditor> editor (proc.createEditor());
    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, pixelScale);
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (image, out);
    std::printf ("%s  %d x %d\n", file.getFileName().toRawUTF8(), editor->getWidth(), editor->getHeight());
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File dir (argc > 1 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])
                                   : juce::File::getCurrentWorkingDirectory());
    dir.createDirectory();

    SiltProcessor proc;
    proc.prepareToPlay (48000.0, 512);

    // feed some audio so the meters have something to show
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    for (int b = 0; b < 200; ++b)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float v = 0.25f * std::sin (0.03f * (float) (b * 512 + i)) * (0.6f + 0.4f * std::sin (0.0004f * (float) (b * 512 + i)));
            buffer.setSample (0, i, v);
            buffer.setSample (1, i, v * 0.9f);
        }
        proc.processBlock (buffer, midi);
    }

    // session recall: a second instance restored from saved state must hold the same values
    {
        proc.loadFactoryPreset (13);
        proc.selectSlot (1);
        proc.loadFactoryPreset (4);
        proc.setQualityFactor (8);
        juce::MemoryBlock state;
        proc.getStateInformation (state);
        SiltProcessor other;
        other.prepareToPlay (48000.0, 512);
        other.setStateInformation (state.getData(), (int) state.getSize());
        bool same = other.getQualityFactor() == 8 && other.getActiveSlot() == 1 && other.getPresetName() == proc.getPresetName()
                    && other.getLatencySamples() == 40;
        for (const auto& d : silt::params::defs())
            same = same && std::abs (d.get (other.readSettings()) - d.get (proc.readSettings())) < 1.0e-6;
        other.selectSlot (0);
        same = same && other.getPresetName() == "Walkie";
        std::printf ("%s  state round trip (params, slots, quality, latency 40)\n", same ? "PASS" : "FAIL");
        proc.setQualityFactor (4);
        proc.selectSlot (0);
        proc.loadFactoryPreset (0);
    }

    proc.param ("age").setValueNotifyingHost (0.58f);
    shoot (proc, dir.getChildFile ("compact.png"));

    proc.collapsedMask = 0;
    proc.param ("squash_on").setValueNotifyingHost (1.0f);
    proc.param ("crush_on").setValueNotifyingHost (0.0f);
    shoot (proc, dir.getChildFile ("strip.png"));

    proc.renderOpen = true;
    proc.openDrawer = 6;
    shoot (proc, dir.getChildFile ("open-wobble.png"));
    proc.openDrawer = 8;
    shoot (proc, dir.getChildFile ("open-output.png"));
    proc.openDrawer = 1;
    proc.uiScaleIndex = 0;
    shoot (proc, dir.getChildFile ("open-noise-75.png"));
    return 0;
}
