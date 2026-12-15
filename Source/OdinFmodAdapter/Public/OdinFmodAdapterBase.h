// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "OdinFmodAdapterBase.generated.h"

class UOdinDecoder;

/**
 * Common base of the components that play ODIN voice through FMOD, positioned at the component.
 * Deactivating the component pauses the voice, activating it resumes it.
 */
UCLASS( Abstract, ClassGroup=(Custom) )
class ODINFMODADAPTER_API UOdinFmodAdapterBase : public USceneComponent
{
	GENERATED_BODY()

public:
	UOdinFmodAdapterBase();

	virtual void BeginPlay() override;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	virtual void Activate(bool bReset = false) override;

	virtual void Deactivate() override;

	/** Plays the given decoder's audio. Pass nullptr to detach the current decoder. The voice then plays silence. */
	UFUNCTION(BlueprintCallable, Category = "Odin|Sound")
	virtual void AssignOdinDecoder(UOdinDecoder* Decoder) PURE_VIRTUAL(UOdinFmodAdapterBase::AssignOdinDecoder, );

	/**
	 * Velocity of the voice source in Unreal units per second, passed to FMOD every tick.
	 * By default the component's own velocity or its owner's if the component has none (non-root components report zero).
	 * Override in C++ or Blueprints to supply a different velocity.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Odin|Sound")
	FVector GetVoiceVelocity() const;

	/**
	 * Returns the FMOD mixer sample rate. Create the decoder with this value when using UOdinFmodAdapter.
	 * Falls back to 48000 while the FMOD runtime system is unavailable.
	 */
	UFUNCTION(BlueprintPure, Category = "Odin|Sound")
	int32 GetFmodSampleRate() const;

protected:

	UPROPERTY(BlueprintReadOnly, Category = "Odin|Sound")
	UOdinDecoder* PlaybackDecoder = nullptr;

	virtual FVector GetVoiceVelocity_Implementation() const;

	// Stops the voice and releases all FMOD objects. Called from EndPlay and (in editor) before FMOD tears down its PIE system.
	virtual void ReleaseFmodResources() PURE_VIRTUAL(UOdinFmodAdapterBase::ReleaseFmodResources, );

	// Pauses the voice while the component is inactive. Can be called before the voice has started.
	virtual void ApplyActiveState() PURE_VIRTUAL(UOdinFmodAdapterBase::ApplyActiveState, );
};
