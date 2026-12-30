// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "fmod_studio.hpp"
#include "OdinFmodAdapterBase.h"
#include "OdinFmodEventAdapter.generated.h"

class UFMODEvent;
class UOdinDecoder;
struct FOdinFmodDecoderPlayback;

/**
 * Plays an ODIN voice through an FMOD Studio event that contains a programmer instrument.
 * Compared to UOdinFmodAdapter the voice is delayed by the stream buffer (StreamBufferMs) in addition to the usual FMOD output latency.
 */
UCLASS( ClassGroup=(Odin), meta=(BlueprintSpawnableComponent) )
class ODINFMODADAPTER_API UOdinFmodEventAdapter : public UOdinFmodAdapterBase
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	virtual void AssignOdinDecoder(UOdinDecoder* Decoder) override;

	/** Sets a parameter of the voice event. The value is also stored in Parameters and applied again if the event restarts. */
	UFUNCTION(BlueprintCallable, Category = "Odin|Sound")
	void SetParameter(FName Name, float Value);

	/** FMOD Studio event to play the voice with. It needs a programmer instrument with Loop Instrument enabled, e.g. on the action sheet. Read in BeginPlay. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Odin|Sound", meta = (ExposeOnSpawn = "true"))
	TObjectPtr<UFMODEvent> Event;

	/** Initial values for event parameters, applied when the event starts. Change at runtime with SetParameter. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Odin|Sound")
	TMap<FName, float> Parameters;

	/**
	 * Size of the FMOD stream buffer in milliseconds. This adds directly to the voice latency. Read when the event starts.
	 * Values below 40 ms cause dropouts and audible noise. Increase the value slightly if you experience dropouts under load.
	 * Limited to 80 ms, because the ODIN plugin discards voice if FMOD requests audio less often than every 100 ms.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Odin|Sound", meta = (ExposeOnSpawn = "true", ClampMin = "20", ClampMax = "80", UIMin = "40", UIMax = "80", ForceUnits = "Milliseconds"))
	int32 StreamBufferMs = 40;

protected:
	virtual void ReleaseFmodResources() override;

	virtual void ApplyActiveState() override;

private:
	// Called by FMOD on its own threads.
	static FMOD_RESULT F_CALL StaticEventCallback(FMOD_STUDIO_EVENT_CALLBACK_TYPE Type, FMOD_STUDIO_EVENTINSTANCE* Event, void* Parameters);

	static FMOD_RESULT F_CALL StaticPcmReadCallback(FMOD_SOUND* Sound, void* Data, unsigned int DataLength);

	// Shared with FMOD's threads.
	TSharedPtr<FOdinFmodDecoderPlayback, ESPMode::ThreadSafe> Playback;

	FMOD::Studio::EventInstance* Instance = nullptr;

	void EnsurePlayback();

	void StartEvent();

	void ReleaseEvent();

	void Update3DAttributes();
};
