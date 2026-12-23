# The KIOKUITO plugin wrapper: what Logic sees (AU / VST3), the controls and the panel.
# The sound itself lives in ../engine.
#
# The identifiers below were chosen once, for the first build (0.1.0), and must never change
# (Logic finds saved projects' plugins by them). Plugin code Kiok is used by no other particledots plugin
# (checked against all 65 codes in the particledots repos on 2026-12-23); Pdot is the shared particledots manufacturer code.

juce_add_plugin(Kiokuito
    COMPANY_NAME                "particledots"
    BUNDLE_ID                   com.particledots.kiokuito
    PLUGIN_MANUFACTURER_CODE    Pdot
    PLUGIN_CODE                 Kiok
    FORMATS                     AU VST3
    PRODUCT_NAME                "KIOKUITO"
    PLUGIN_NAME                 "KIOKUITO"
    DESCRIPTION                 "Two-deck tape looper (inspired by the Instruo Lubadh, not affiliated)"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    VST3_CATEGORIES             Fx Delay
    # A MIDI-controlled effect: Logic lists it in Audio FX slots (Audio Units > particledots) and in the instrument slot
    # (AU MIDI-controlled Effects > particledots), as with Hashigo LPF, MODUQUAD and Resona.
    AU_MAIN_TYPE                kAudioUnitType_MusicEffect
)

target_sources(Kiokuito PRIVATE
    Source/Parameters.h
    Source/Parameters.cpp
    Source/PluginProcessor.h
    Source/PluginProcessor.cpp
    Source/PluginEditor.h
    Source/PluginEditor.cpp
    Source/Controls.h
    Source/Controls.cpp
    Source/Style.h
)

target_compile_definitions(Kiokuito PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(Kiokuito
    PRIVATE
        kiokuito_engine
        KiokuitoFonts
        juce::juce_audio_processors
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
