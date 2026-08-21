// Fill out your copyright notice in the Description page of Project Settings.


#include "OdinFmodAdapterComponent.h"
#include "OdinFmodAdapter.h"
#include "fmod_errors.h"
#include "FMODEvent.h"
#include "FMODStudioModule.h"
#include "OdinAudio/OdinDecoder.h"
#include "OdinAudio/OdinSoundGenerator.h"

// Sets default values for this component's properties
UOdinFmodAdapterComponent::UOdinFmodAdapterComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UOdinFmodAdapterComponent::AssignOdinDecoder(UOdinDecoder* Decoder)
{
	if (!IsValid(Decoder))
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("Cannot assign an invalid Odin decoder."));
		return;
	}

	{
		FScopeLock GeneratorLock(&SoundGeneratorCriticalSection);
		if (SoundGenerator.IsValid())
		{
			SoundGenerator->Close();
			SoundGenerator.Reset();
		}

		PlaybackDecoder = Decoder;
		SoundGenerator = MakeShared<FOdinSoundGenerator, ESPMode::ThreadSafe>();
		SoundGenerator->SetOdinDecoder(Decoder);
	}

	const int32 FmodSampleRate = GetFmodSampleRate();
	if (Decoder->SampleRate != FmodSampleRate)
	{
		UE_LOG(
			OdinFmodAdapter,
			Warning,
			TEXT("The Odin decoder uses %d Hz, but FMOD mixes at %d Hz. Construct the decoder with Get Fmod Sample Rate to avoid incorrect playback speed."),
			Decoder->SampleRate,
			FmodSampleRate);
	}
}

void UOdinFmodAdapterComponent::UnassignOdinDecoder()
{
	FScopeLock GeneratorLock(&SoundGeneratorCriticalSection);
	if (SoundGenerator.IsValid())
	{
		SoundGenerator->Close();
		SoundGenerator.Reset();
	}

	PlaybackDecoder = nullptr;
}

void UOdinFmodAdapterComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PlayVoiceTimerHandle);
	}

	ReleaseOdinDSP();
	UnassignOdinDecoder();
	Super::EndPlay(EndPlayReason);
}

FMOD_RESULT F_CALL UOdinFmodAdapterComponent::OdinDSPReadCallback(
	FMOD_DSP_STATE* DSPState,
	float* InBuffer,
	float* OutBuffer,
	const unsigned int Length,
	const int InChannels,
	int* OutChannels)
{
	if (!DSPState || !DSPState->functions || !OutBuffer || !OutChannels)
	{
		return FMOD_ERR_INVALID_PARAM;
	}

	void* UserData = nullptr;
	const FMOD_RESULT UserDataResult = DSPState->functions->getuserdata(DSPState, &UserData);
	if (UserDataResult != FMOD_OK || !UserData)
	{
		return UserDataResult == FMOD_OK ? FMOD_ERR_INVALID_HANDLE : UserDataResult;
	}

	UOdinFmodAdapterComponent* Instance = static_cast<UOdinFmodAdapterComponent*>(UserData);
	return Instance->ReadOdinAudio(OutBuffer, Length, OutChannels);
}

void UOdinFmodAdapterComponent::PlayOdinVoice(UFMODEvent* OdinVoiceEvent, UOdinDecoder* Decoder)
{
	if (!IsValid(OdinVoiceEvent) || !IsValid(Decoder))
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("Play Odin Voice requires a valid FMOD event and Odin decoder."));
		return;
	}

	AssignOdinDecoder(Decoder);
	SetEvent(OdinVoiceEvent);

	Activate();
	Play();

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(
			PlayVoiceTimerHandle,
			this,
			&UOdinFmodAdapterComponent::PlayOdinVoiceInternal,
			0.2f,
			false);
	}
}

void UOdinFmodAdapterComponent::PlayOdinVoiceInternal()
{
	if (!StudioInstance || !StudioInstance->isValid())
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("No FMOD event instance is available to attach the Odin DSP to."));
		return;
	}

	FMOD::Studio::System* System = IFMODStudioModule::Get().GetStudioSystem(EFMODSystemContext::Runtime);
	if (!System)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("The FMOD Studio runtime system is unavailable."));
		return;
	}

	FMOD::System* CoreSystem = nullptr;
	const FMOD_RESULT CoreSystemResult = System->getCoreSystem(&CoreSystem);
	if (CoreSystemResult != FMOD_OK || !CoreSystem)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("Cannot get the FMOD Core System: %hs"), FMOD_ErrorString(CoreSystemResult));
		return;
	}

	ReleaseOdinDSP();

	FMOD_DSP_DESCRIPTION desc = { 0 };
	desc.pluginsdkversion = FMOD_PLUGIN_SDK_VERSION;
	desc.read = OdinDSPReadCallback;
	desc.userdata = this;
	desc.numoutputbuffers = 1;

	const FMOD_RESULT CreateResult = CoreSystem->createDSP(&desc, &OdinDSP);
	if (CreateResult != FMOD_OK)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("Cannot create the Odin FMOD DSP: %hs"), FMOD_ErrorString(CreateResult));
		OdinDSP = nullptr;
		return;
	}

	FMOD_STUDIO_PLAYBACK_STATE PlaybackState;
	const FMOD_RESULT PlaybackStateResult = StudioInstance->getPlaybackState(&PlaybackState);
	if (PlaybackStateResult != FMOD_OK || PlaybackState != FMOD_STUDIO_PLAYBACK_PLAYING)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("The FMOD event instance is not playing."));
		ReleaseOdinDSP();
		return;
	}

	const FMOD_RESULT ChannelGroupResult = StudioInstance->getChannelGroup(&ChannelGroup);
	if (ChannelGroupResult != FMOD_OK || !ChannelGroup)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("Cannot get the FMOD channel group: %hs"), FMOD_ErrorString(ChannelGroupResult));
		ReleaseOdinDSP();
		return;
	}

	const FMOD_RESULT AddDSPResult = ChannelGroup->addDSP(1, OdinDSP);
	if (AddDSPResult != FMOD_OK)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("Cannot add the Odin DSP to the FMOD channel group: %hs"), FMOD_ErrorString(AddDSPResult));
		ReleaseOdinDSP();
		return;
	}

	UE_LOG(OdinFmodAdapter, Log, TEXT("Added the Odin v2 decoder DSP to the FMOD channel group."));
}

void UOdinFmodAdapterComponent::ReleaseOdinDSP()
{
	if (ChannelGroup && OdinDSP)
	{
		const FMOD_RESULT RemoveResult = ChannelGroup->removeDSP(OdinDSP);
		if (RemoveResult != FMOD_OK && RemoveResult != FMOD_ERR_INVALID_HANDLE)
		{
			UE_LOG(OdinFmodAdapter, Warning, TEXT("Cannot remove the Odin DSP from its FMOD channel group: %hs"), FMOD_ErrorString(RemoveResult));
		}
	}

	ChannelGroup = nullptr;

	if (OdinDSP)
	{
		const FMOD_RESULT ReleaseResult = OdinDSP->release();
		if (ReleaseResult != FMOD_OK && ReleaseResult != FMOD_ERR_INVALID_HANDLE)
		{
			UE_LOG(OdinFmodAdapter, Warning, TEXT("Cannot release the Odin FMOD DSP: %hs"), FMOD_ErrorString(ReleaseResult));
		}
		OdinDSP = nullptr;
	}
}

FMOD_RESULT UOdinFmodAdapterComponent::ReadOdinAudio(
	float* Data,
	const unsigned int FrameCount,
	int* OutputChannels)
{
	if (!Data || !OutputChannels)
	{
		return FMOD_ERR_INVALID_PARAM;
	}

	FScopeLock GeneratorLock(&SoundGeneratorCriticalSection);
	*OutputChannels = IsValid(PlaybackDecoder) && PlaybackDecoder->bStereo ? 2 : 1;

	const int32 RequestedSampleCount = static_cast<int32>(FrameCount) * *OutputChannels;
	FMemory::Memzero(Data, static_cast<SIZE_T>(RequestedSampleCount) * sizeof(float));

	if (!SoundGenerator.IsValid() || !IsValid(PlaybackDecoder))
	{
		return FMOD_OK;
	}

	const int32 GeneratedSampleCount = SoundGenerator->OnGenerateAudio(Data, RequestedSampleCount);
	if (GeneratedSampleCount != RequestedSampleCount)
	{
		UE_LOG(
			OdinFmodAdapter,
			Warning,
			TEXT("Odin generated %d of %d requested audio samples."),
			GeneratedSampleCount,
			RequestedSampleCount);
	}

	return FMOD_OK;
}

int32 UOdinFmodAdapterComponent::GetFmodSampleRate() const
{
	constexpr int32 DefaultSampleRate = 48000;

	FMOD::Studio::System* StudioSystem = IFMODStudioModule::Get().GetStudioSystem(EFMODSystemContext::Runtime);
	if (!StudioSystem)
	{
		return DefaultSampleRate;
	}

	FMOD::System* CoreSystem = nullptr;
	if (StudioSystem->getCoreSystem(&CoreSystem) != FMOD_OK || !CoreSystem)
	{
		return DefaultSampleRate;
	}

	int SampleRate = DefaultSampleRate;
	return CoreSystem->getSoftwareFormat(&SampleRate, nullptr, nullptr) == FMOD_OK ? SampleRate : DefaultSampleRate;
}

