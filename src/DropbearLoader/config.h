#define PLUG_NAME "Dropbear Loader"
#define PLUG_MFR "Koalatee Audio"
#define PLUG_VERSION_HEX 0x00050001
#define PLUG_VERSION_STR "0.5.1"
#define PLUG_UNIQUE_ID 'DBLR'
#define PLUG_MFR_ID 'KAUD'
#define PLUG_URL_STR "https://github.com/Koalatee-Audio/Dropbear-Loader"
#define PLUG_EMAIL_STR ""
#define PLUG_COPYRIGHT_STR "Copyright 2026 Koalatee Audio"
#define PLUG_CLASS_NAME DropbearLoader

#define BUNDLE_NAME "Dropbear Loader"
#define BUNDLE_MFR "Koalatee Audio"
#define BUNDLE_DOMAIN "com"

#define SHARED_RESOURCES_SUBPATH "DropbearLoader"

// Both formats expose at most stereo host I/O. Three-amp mode keeps three
// internal DSP paths, but the centre amp is folded into the stereo outputs.
// The standalone host derives its RtAudio stream directly from this maximum,
// so a 3-channel request would silently fail on ordinary 2-channel interfaces.
#define PLUG_CHANNEL_IO "1-1 2-2"

#define PLUG_LATENCY 0
#define PLUG_TYPE 0
#define PLUG_DOES_MIDI_IN 0
#define PLUG_DOES_MIDI_OUT 0
#define PLUG_DOES_MPE 0
#define PLUG_DOES_STATE_CHUNKS 1
#define PLUG_HAS_UI 1
#define PLUG_WIDTH 1080
// Height includes a clear gap between the CAB / ROOM row and the footer.
#define PLUG_HEIGHT 848
#define PLUG_FPS 60
#define PLUG_SHARED_RESOURCES 0
// Let the host resize/scale the editor (VST3 view resize in DAWs such as
// Reaper). The layout is computed from the graphics bounds, so it adapts.
#define PLUG_HOST_RESIZE 1

#define VST3_SUBCATEGORY "Fx"
#define VST3_TUID_COMPATIBILITY 0

#define CLAP_DESCRIPTION "Configurable multi-band NAM amp and IR processor"
#define CLAP_FEATURES "audio-effect"

#define APP_NUM_CHANNELS 2
#define APP_N_VECTOR_WAIT 0
#define APP_MULT 1
#define APP_COPY_AUV3 0
#define APP_SIGNAL_VECTOR_SIZE 64

// IText uses DEFAULT_FONT for every style that does not name an icon font.
// Bind that neutral ID to the bundled IBM Plex Sans Medium file in mLayoutFunc
// instead of relying on iPlug2's "Roboto-Regular" default, which has no
// bundled font.
#define DEFAULT_FONT "DropbearLoaderUIFont"

#define SPACEMONO_FN "space-mono-regular.ttf"
#define SPACEGROTESK_FN "space-grotesk-medium.ttf"
#define IBMPLEXSANS_FN "ibm-plex-sans-medium.ttf"
#define FONTAUDIO_FN "fontaudio.ttf"
#define REMIXICON_FN "remixicon.ttf"
#define DROPBEAR_LOGO_FN "dropbear-logo.png"
#define DROPBEAR_LOGO_2X_FN "dropbear-logo@2x.png"
