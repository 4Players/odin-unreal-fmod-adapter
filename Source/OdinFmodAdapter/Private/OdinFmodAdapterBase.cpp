// Fill out your copyright notice in the Description page of Project Settings.

#include "OdinFmodAdapterBase.h"
#include "FMODStudioModule.h"
#include "fmod_studio.hpp"
#include "GameFramework/Actor.h"
#include "OdinAudio/OdinDecoder.h"

UOdinFmodAdapterBase::UOdinFmodAdapterBase()
{
	PrimaryComponentTick.bCanEverTick = true;
	bAutoActivate = true;
}

void UOdinFmodAdapterBase::BeginPlay()
{
	Super::BeginPlay();

#if WITH_EDITOR
	// copying FMODAudioComponent pattern. Required due to FMOD cleanup being done before Unreal EndPlay calls when in PIE
	IFMODStudioModule::Get().PreEndPIEEvent().AddUObject(this, &UOdinFmodAdapterBase::ReleaseFmodResources);
#endif
}

void UOdinFmodAdapterBase::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
#if WITH_EDITOR
	IFMODStudioModule::Get().PreEndPIEEvent().RemoveAll(this);
#endif
	ReleaseFmodResources();

	Super::EndPlay(EndPlayReason);
}

void UOdinFmodAdapterBase::Activate(bool bReset)
{
	Super::Activate(bReset);
	ApplyActiveState();
}

void UOdinFmodAdapterBase::Deactivate()
{
	Super::Deactivate();
	// Deactivate stops the tick, but TickComponent has to keep draining the decoder while the voice is paused.
	SetComponentTickEnabled(true);
	ApplyActiveState();
}

FVector UOdinFmodAdapterBase::GetVoiceVelocity_Implementation() const
{
	// Movement only updates the velocity of the actor's root component, so a child component usually reports zero.
	const FVector OwnVelocity = GetComponentVelocity();
	const AActor* Owner = GetOwner();
	return (!OwnVelocity.IsNearlyZero() || !Owner) ? OwnVelocity : Owner->GetVelocity();
}

int32 UOdinFmodAdapterBase::GetFmodSampleRate() const
{
	FMOD::System* CoreSystem = nullptr;
	int SampleRate = 0;
	FMOD::Studio::System* System = IFMODStudioModule::Get().GetStudioSystem(EFMODSystemContext::Runtime);
	if (System && System->getCoreSystem(&CoreSystem) == FMOD_OK && CoreSystem->getSoftwareFormat(&SampleRate, nullptr, nullptr) == FMOD_OK)
	{
		return SampleRate;
	}
	return 48000;
}
