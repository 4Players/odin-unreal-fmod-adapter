// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "FMODAudioComponent.h"
#include "fmod_studio.hpp"
#include "OdinFmodAdapterComponent.generated.h"

class FOdinSoundGenerator;
class UOdinDecoder;

UCLASS(BlueprintType, Blueprintable, meta = (BlueprintSpawnableComponent))
class ODINFMODADAPTER_API UOdinFmodAdapterComponent : public UFMODAudioComponent
{
	GENERATED_BODY()

public:
	// Sets default values for this component's properties
	UOdinFmodAdapterComponent();

	virtual void EndPlay(EEndPlayReason::Type EndPlayReason) override;

	/**
	 * Starts an FMOD event and supplies it with audio from an Odin v2 decoder.
	 * The decoder must already be registered to the desired room and peer.
	 */
	UFUNCTION(BlueprintCallable, Category = "Audio|Odin|FMOD")
	void PlayOdinVoice(UFMODEvent* OdinVoiceEvent, UOdinDecoder* Decoder);

	/** Assigns an Odin v2 decoder without starting an FMOD event. */
	UFUNCTION(BlueprintCallable, Category = "Audio|Odin|FMOD", meta = (Keywords = "Connect Decoder"))
	void AssignOdinDecoder(UOdinDecoder* Decoder);

	/** Disconnects the current decoder. The component can be reused afterwards. */
	UFUNCTION(BlueprintCallable, Category = "Audio|Odin|FMOD", meta = (Keywords = "Disconnect Clear Decoder"))
	void UnassignOdinDecoder();

	/**
	 * Returns the FMOD mixer sample rate. Use this value when constructing the Odin decoder.
	 * Falls back to 48 kHz while the FMOD runtime system is unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Audio|Odin|FMOD")
	int32 GetFmodSampleRate() const;

protected:

	UPROPERTY(BlueprintReadOnly, Category = "Odin|Sound")
	UOdinDecoder* PlaybackDecoder = nullptr;

	TSharedPtr<FOdinSoundGenerator, ESPMode::ThreadSafe> SoundGenerator;
	FCriticalSection SoundGeneratorCriticalSection;
	FMOD::DSP* OdinDSP = nullptr;
	FMOD::ChannelGroup* ChannelGroup = nullptr;
	FTimerHandle PlayVoiceTimerHandle;

	void PlayOdinVoiceInternal();
	void ReleaseOdinDSP();
	FMOD_RESULT ReadOdinAudio(float* Data, unsigned int FrameCount, int* OutputChannels);

	static FMOD_RESULT F_CALL OdinDSPReadCallback(
		FMOD_DSP_STATE* DSPState,
		float* InBuffer,
		float* OutBuffer,
		unsigned int Length,
		int InChannels,
		int* OutChannels);
};
