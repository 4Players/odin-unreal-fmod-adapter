# Unreal Plugin: Odin FMOD Adapter

![FMOD and ODIN](/img/fmod_unreal_odin_header.jpg)

This is an additional Unreal Engine plugin, providing you with Scene Components integrating the [ODIN Voice Chat Plugin](https://odin.4players.io/voice-chat/) with
the [FMOD Audio Solution](https://www.fmod.com/docs/2.03/unreal/welcome.html) in Unreal.

## Guide

Following is a guide on how to integrate the Plugin in your Unreal Engine project. Alternatively you can look it up in our [Developer Documentation](https://docs.4players.io/voice/unreal/guides/odin-fmod-unreal/#usage).

## Getting Started

To use the Component we recommend the following:

- Basic knowledge of Unreal as well as FMOD
- The FMOD Plugin for Unreal, which you can get [here](https://www.fmod.com/download#fmodforunreal)
- The ODIN 2 Voice Chat Plugin, available [here](https://github.com/4Players/odin-sdk-unreal/releases)

To set up FMOD in your project, please follow FMOD's in-depth integration-tutorial. You can find the
tutorial [here](https://www.fmod.com/docs/2.03/unreal/welcome.html).

To set up the ODIN Voice Chat Plugin, please take a look at our Getting-Started guide, which you can find [here](https://docs.4players.io/voice/unreal/).

This readme will show you the changes to make, when integrating Odin with FMOD based on the outcome of the Getting Started Guide - as most steps are identical to the usual integration of Odin in your Unreal Project and we only need to exchange a few nodes and scene components in the end.

 A minimal sample is available in our [Minimal Sample Repository](https://github.com/4Players/odin-unreal-minimal-samples/tree/v2.x/fmod-adapter-sample). A sophisticated example of the Odin 1 version of this plugin can be found in a branch of our [Demo Project Repository](https://github.com/4Players/odin-unreal-demo/tree/fmod-adapter-sample).

## Plugin Structure

The plugin contains two components that work as a substitute for the [UOdinSynthComponent](https://docs.4players.io/voice/unreal/blueprint-reference/odin-synth-component/). Both play one peer's voice through FMOD, positioned at the component:

| | `UOdinFmodEventAdapter` (programmer instrument) | `UOdinFmodAdapter` (DSP) |
|---|---|---|
| Added latency | The stream buffer, `StreamBufferMs` (40 ms by default) | None beyond FMOD's normal output latency |
| Spatialization | The event's spatializer, authored in FMOD Studio | FMOD pan DSP, configured on the component |
| Mixing and effects | Everything an FMOD Studio event offers, per voice | Through the Studio bus in `VoiceBusPath` |
| Good fit for | Proximity chat where sound designers control each voice in FMOD Studio | Radio and other low latency voice, voices that share one effect chain |

Both derive from the abstract `UOdinFmodAdapterBase`, which provides `Assign Odin Decoder`, `Get Voice Velocity` and `Get Fmod Sample Rate`. Use the base class for variables, casts and `Get Component by Class` in your Blueprints. You can then switch adapters by replacing the component, without changing the code that assigns the decoder.

## Usage

### Installation

You can install the plugin similarly to the Odin plugin:
1. Download the Code of this repository.
2. Unpack and copy to your Unreal Project's `Plugins` folder. If not present, create the folder manually.
3. Follow the steps below to implement the Adapter Component in your game!

### FMOD Studio

For the `UOdinFmodEventAdapter`, set up an event in FMOD Studio:

1. Create an event, for example `event:/Voice/OdinVoice`.
2. Add a programmer instrument to the event's action sheet. A programmer instrument on the timeline works too if it is set to async.
3. Select the programmer instrument, enable its `Loop Instrument` toggle and leave the play count at infinite. This is required. Without it the event ends after 10 seconds and the voice stays silent from then on.
4. Keep the spatializer on the event's master track for positional voice, or remove it for radio.
5. Add the effects, parameters and bus routing your project needs.
6. Assign the event to a bank and build the banks.

The `UOdinFmodAdapter` needs no event. To let sound designers mix the voice, create a group bus named `Voice` in the FMOD Studio mixer. If the bus in `VoiceBusPath` doesn't exist, the voice is routed to the master bus.

### Integrating the Adapter in your Unreal Project

1. Add one of the adapters to the actor that represents the speaking peer, usually that peer's character. Use it in place of the `OdinSynthComponent` from the [Odin Unreal Guide](https://docs.4players.io/voice/unreal/manual/).
   If you use the `UOdinFmodEventAdapter`, also select your FMOD event in the component's `Event` property. It has to be set before the component's `BeginPlay`. To create the component at runtime in a Blueprint, use the `Add Component by Class` node with the class `Odin Fmod Event Adapter` and choose the event in the `Event` pin.
2. Call `Assign Odin Decoder` on the adapter with the peer's decoder, for example in your `OnPeerJoined` event handler. The decoder can use any sample rate, FMOD resamples the voice if needed.
3. When the peer leaves, call `Assign Odin Decoder` without a decoder. The voice then plays silence.

Deactivating the component pauses the voice, and activating it resumes it.

`StreamBufferMs` of the `UOdinFmodEventAdapter` adds directly to the latency. Increase it slightly if you experience dropouts under load. Don't use values below 40 ms, because they cause dropouts and audible noise. The buffer is limited to 80 ms, because the ODIN plugin treats gaps of more than 100 ms between audio requests as a stall and discards voice to catch up.

### Upgrading from `UOdinFmodAdapterComponent`

Earlier versions contained a single `UOdinFmodAdapterComponent`, which played the voice through an FMOD event. The plugin redirects it to `UOdinFmodAdapter`, so existing Blueprints keep loading. The `UOdinFmodAdapter` doesn't use an FMOD event, so check these points after the update:

1. `Play Odin Voice` is redirected to `Assign Odin Decoder`, which has no event input, so the Blueprint compiler reports the old input. Refresh the node to remove it.
2. `Unassign Odin Decoder` is redirected to `Assign Odin Decoder` without a decoder. No change is needed.
3. The `UOdinFmodAdapter` sends the voice directly to the FMOD mixer, so attenuation and effects of the old event no longer apply. Set the attenuation on the component, and add effects to the Studio bus in `VoiceBusPath`.
4. Resave the Blueprints.

To keep the voice in an FMOD event, replace the component with `UOdinFmodEventAdapter` and add a programmer instrument to your event as described above. The old component didn't need one. Without it the voice is silent.

C++ code has to be changed by hand, as redirects only apply to assets.

## Conclusion

This simple implementation of an Odin to FMOD adapter for Unreal is a good starting point to give you the control over
the audio playback that you need for your Odin Integration in your project. It is flexible enough to enable your Audio Engineers and Unreal Programmers to make changes to the behavior and acoustics of your Voice Chat.

This is only a starting point of your Odin Integration with FMOD and the Unreal Engine. Feel free to check out any other
learning resources and adapt the material like needed, e.g. create realistic or out of this world dynamic immersive
experiences with [FMOD Spatial Audio](https://www.fmod.com/docs/2.02/studio/advanced-topics.html#spatialization-options)
aka "_proximity chat_" or "_positional audio_":

- [FMOD Spatial Audio](https://www.fmod.com/docs/2.02/studio/advanced-topics.html#spatialization-options)
- [Video Tutorial Series on Odin and Unreal Engine](https://www.youtube.com/playlist?list=PLAe4Im8mFTAuFFrFKnnl_MMJi8de7dYHs)
- [ODIN Voice General Introduction](https://docs.4players.io/voice/introduction/)
- [ODIN Voice Unreal SDK Blueprint Reference](https://docs.4players.io/voice/unreal/blueprint-reference/)
