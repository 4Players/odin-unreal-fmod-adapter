// Fill out your copyright notice in the Description page of Project Settings.

#include "OdinFmodAdapter.h"
#include "OdinFmodAdapterModule.h"
#include "fmod_studio.hpp"
#include "FMODStudioModule.h"
#include "FMODUtils.h"
#include "odin.h"
#include "OdinFunctionLibrary.h"
#include "OdinAudio/OdinDecoder.h"
#include "OdinAudio/OdinSoundGenerator.h"

void UOdinFmodAdapter::EnsureSoundGenerator()
{
	if (!SoundGenerator)
	{
		SoundGenerator = MakeShared<FOdinSoundGenerator, ESPMode::ThreadSafe>();
	}
}

void UOdinFmodAdapter::AssignOdinDecoder(UOdinDecoder* Decoder)
{
	EnsureSoundGenerator();

	if (nullptr == Decoder)
	{
		// Detached on purpose, so GenerateVoice shouldn't log a warning.
		bLoggedMissingDecoder.Store(true);
		bHasDecoder = false;
		SoundGenerator->SetOdinDecoder(nullptr);
		PlaybackDecoder = nullptr;
		UE_LOG(OdinFmodAdapter, Log, TEXT("OdinFmodAdapter[%s]: decoder detached"), *GetPathName());
		return;
	}

	this->PlaybackDecoder = Decoder;

	DecoderChannels = Decoder->bStereo ? 2 : 1;
	SoundGenerator->SetOdinDecoder(Decoder);
	bLoggedMissingDecoder.Store(false);
	bHasDecoder = true;

	const bool bHandleValid = Decoder->GetHandle().IsValid();
	UE_LOG(OdinFmodAdapter, Warning,
		TEXT("OdinFmodAdapter[%s]: decoder assigned (Decoder=%s, HandleValid=%s, SampleRate=%d, Channels=%d, NetMode=%d)"),
		*GetPathName(), *Decoder->GetPathName(), bHandleValid ? TEXT("true") : TEXT("false"),
		Decoder->SampleRate, Decoder->bStereo ? 2 : 1, GetWorld() ? static_cast<int32>(GetWorld()->GetNetMode()) : -1);

	UpdateChannelFrequency();
}

void UOdinFmodAdapter::UpdateChannelFrequency()
{
	if (!Channel || !PlaybackDecoder) return;

	// By default the channel runs at the mixer rate, which changes the pitch if the decoder's rate is different.
	// With the decoder's rate set, FMOD resamples the voice.
	if (Channel->setFrequency(static_cast<float>(PlaybackDecoder->SampleRate)) != FMOD_OK)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("OdinFmodAdapter[%s]: failed to set the channel to the decoder sample rate %d"),
			*GetPathName(), PlaybackDecoder->SampleRate);
	}
}

void UOdinFmodAdapter::SetAttenuation(EFmodDspPan3dRolloffType InRolloffType, float InMinimumDistance, float InMaximumDistance, EFmodDspPan3dExtentMode InExtentMode, float InSoundSize, float InMinimumExtent, float InOutputGain)
{
	this->RolloffType = InRolloffType;
	this->MinimumDistance = InMinimumDistance;
	this->MaximumDistance = InMaximumDistance;
	this->ExtentMode = InExtentMode;
	this->SoundSize = InSoundSize;
	this->MinimumExtent = InMinimumExtent;
	this->OutputGain = InOutputGain;

	UpdateAttenuationSettings();

	Update3DPosition();
}

UOdinFmodAdapter* UOdinFmodAdapter::GetAdapter(FMOD_DSP_STATE* DspState)
{
	void* UserData = nullptr;
	DspState->functions->getuserdata(DspState, &UserData);
	return static_cast<UOdinFmodAdapter*>(UserData);
}

#if FMOD_PLUGIN_SDK_VERSION >= 204
FMOD_RESULT F_CALL UOdinFmodAdapter::StaticProcessCallback(FMOD_DSP_STATE* DspState, unsigned int Length, const FMOD_DSP_BUFFER* /*InBuffer*/, const FMOD_DSP_BUFFER* OutBuffer)
{
	if (!OutBuffer || !OutBuffer->buffer)
		return FMOD_ERR_INVALID_PARAM;

	// One channel, as set with outchannels in BeginPlay.
	UOdinFmodAdapter* Adapter = GetAdapter(DspState);
	if (!Adapter)
	{
		FMemory::Memzero(OutBuffer->buffer, sizeof(float) * Length);
		return FMOD_OK;
	}
	Adapter->GenerateVoice(OutBuffer->buffer, static_cast<int32>(Length));
	return FMOD_OK;
}
#else
FMOD_RESULT F_CALL UOdinFmodAdapter::StaticReadCallback(FMOD_DSP_STATE* DspState, float* /*InBuffer*/, float* OutBuffer, unsigned int Length, int /*InChannels*/, int* OutChannels)
{
	if (!OutBuffer)
		return FMOD_ERR_INVALID_PARAM;

	*OutChannels = 1;

	UOdinFmodAdapter* Adapter = GetAdapter(DspState);
	if (!Adapter)
	{
		FMemory::Memzero(OutBuffer, sizeof(float) * Length);
		return FMOD_OK;
	}
	Adapter->GenerateVoice(OutBuffer, static_cast<int32>(Length));
	return FMOD_OK;
}
#endif

void UOdinFmodAdapter::Update3DPosition()
{
	if (!Channel || !PanDsp) return;

	FMOD::Studio::System* System = IFMODStudioModule::Get().GetStudioSystem(EFMODSystemContext::Runtime);
	if (!System) return;

	FMOD_3D_ATTRIBUTES Absolute = { 0 };
	FMODUtils::Assign(Absolute, GetComponentTransform());
	Absolute.velocity = FMODUtils::ConvertWorldVector(GetVoiceVelocity());

	int NumListeners = 0;
	if (System->getNumListeners(&NumListeners) != FMOD_OK || NumListeners < 1) return;
	NumListeners = FMath::Min(NumListeners, FMOD_MAX_LISTENERS);

	auto Dot = [](const FMOD_VECTOR& A, const FMOD_VECTOR& B) { return A.x * B.x + A.y * B.y + A.z * B.z; };
	auto Sub = [](const FMOD_VECTOR& A, const FMOD_VECTOR& B) { return FMOD_VECTOR{ A.x - B.x, A.y - B.y, A.z - B.z }; };

	FMOD_DSP_PARAMETER_3DATTRIBUTES_MULTI Attributes = { 0 };
	int Count = 0;
	for (int ListenerIndex = 0; ListenerIndex < NumListeners; ++ListenerIndex)
	{
		FMOD_3D_ATTRIBUTES Listener = { 0 };
		if (System->getListenerAttributes(ListenerIndex, &Listener) != FMOD_OK) continue;

		float Weight = 1.0f;
		System->getListenerWeight(ListenerIndex, &Weight);

		// FMOD is left-handed: right = up x forward.
		const FMOD_VECTOR& L = Listener.forward;
		const FMOD_VECTOR& U = Listener.up;
		const FMOD_VECTOR R = { U.y * L.z - U.z * L.y, U.z * L.x - U.x * L.z, U.x * L.y - U.y * L.x };
		auto ToListenerSpace = [&](const FMOD_VECTOR& V) { return FMOD_VECTOR{ Dot(V, R), Dot(V, U), Dot(V, L) }; };

		FMOD_3D_ATTRIBUTES& Rel = Attributes.relative[Count];
		Rel.position = ToListenerSpace(Sub(Absolute.position, Listener.position));
		Rel.velocity = ToListenerSpace(Sub(Absolute.velocity, Listener.velocity));
		Rel.forward = ToListenerSpace(Absolute.forward);
		Rel.up = ToListenerSpace(Absolute.up);
		Attributes.weight[Count] = Weight;
		++Count;
	}
	if (Count == 0) return;

	Attributes.numlisteners = Count;
	Attributes.absolute = Absolute;

	PanDsp->setParameterData(FMOD_DSP_PAN_3D_POSITION, &Attributes, sizeof(FMOD_DSP_PARAMETER_3DATTRIBUTES_MULTI));
}

void UOdinFmodAdapter::UpdateAttenuationSettings()
{
	if (Channel)
	{
		Channel->setVolume(OutputGain);
	}

	if (!PanDsp) return;

	PanDsp->setParameterInt(FMOD_DSP_PAN_3D_ROLLOFF, static_cast<int>(RolloffType));
	PanDsp->setParameterFloat(FMOD_DSP_PAN_3D_MIN_DISTANCE, MinimumDistance);
	PanDsp->setParameterFloat(FMOD_DSP_PAN_3D_MAX_DISTANCE, MaximumDistance);
	PanDsp->setParameterInt(FMOD_DSP_PAN_3D_EXTENT_MODE, static_cast<int>(ExtentMode));
	PanDsp->setParameterFloat(FMOD_DSP_PAN_3D_SOUND_SIZE, SoundSize);
	PanDsp->setParameterFloat(FMOD_DSP_PAN_3D_MIN_EXTENT, MinimumExtent);
}

void UOdinFmodAdapter::BeginPlay()
{
	Super::BeginPlay();

	UE_LOG(OdinFmodAdapter, Warning, TEXT("OdinFmodAdapter[%s]: BeginPlay (NetMode=%d)"), *GetPathName(),
		GetWorld() ? static_cast<int32>(GetWorld()->GetNetMode()) : -1);

	FMOD::Studio::System* System = IFMODStudioModule::Get().GetStudioSystem(EFMODSystemContext::Runtime);
	if (!System)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("OdinFmodAdapter[%s]: no FMOD Studio runtime system"), *GetPathName());
		return;
	}
	FMOD::System* CoreSystem = nullptr;
	System->getCoreSystem(&CoreSystem);

	// Must exist before the channel starts, because the mixer thread reads the pointer without a lock.
	EnsureSoundGenerator();

	FMOD_DSP_DESCRIPTION Description = { 0 };
	Description.pluginsdkversion = FMOD_PLUGIN_SDK_VERSION;
	Description.userdata = this;
#if FMOD_PLUGIN_SDK_VERSION >= 204
	Description.mode = FMOD_DSP_MODE_GENERATOR;
	Description.outchannels = 1;
	// A DSP without input goes idle after the cooldown, which is 0 by default.
	Description.defaultcooldown = FMOD_DSP_COOLDOWN_INFINITE;
	Description.process = StaticProcessCallback;
#else
	Description.numoutputbuffers = 1;
	Description.read = StaticReadCallback;
#endif

	if (CoreSystem->createDSP(&Description, &OdinDsp) != FMOD_OK)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("OdinFmodAdapter[%s]: failed to create Odin DSP"), *GetPathName());
		OdinDsp = nullptr;
		return;
	}

	FMOD::ChannelGroup* OutputGroup = nullptr;
	if (!VoiceBusPath.IsEmpty())
	{
		if (System->getBus(TCHAR_TO_UTF8(*VoiceBusPath), &VoiceBus) == FMOD_OK && VoiceBus->lockChannelGroup() == FMOD_OK)
		{
			// The channel group is created asynchronously.
			System->flushCommands();
			if (VoiceBus->getChannelGroup(&OutputGroup) != FMOD_OK)
			{
				OutputGroup = nullptr;
			}
		}
		else
		{
			VoiceBus = nullptr;
		}

		if (!OutputGroup)
		{
			UE_LOG(OdinFmodAdapter, Warning, TEXT("OdinFmodAdapter[%s]: FMOD bus '%s' not found, routing voice to the master bus"),
				*GetPathName(), *VoiceBusPath);
		}
	}
	if (!OutputGroup)
	{
		CoreSystem->getMasterChannelGroup(&OutputGroup);
	}

	// Starts paused, ApplyActiveState resumes it.
	if (CoreSystem->playDSP(OdinDsp, OutputGroup, true, &Channel) != FMOD_OK)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("OdinFmodAdapter[%s]: failed to play Odin DSP"), *GetPathName());
		Channel = nullptr;
		return;
	}

	// 0 is the highest priority, so game sounds can't steal the channel.
	Channel->setPriority(0);

	if (bSpatialize && CoreSystem->createDSPByType(FMOD_DSP_TYPE_PAN, &PanDsp) == FMOD_OK)
	{
		if (Channel->addDSP(FMOD_CHANNELCONTROL_DSP_HEAD, PanDsp) == FMOD_OK)
		{
			PanDsp->setParameterInt(FMOD_DSP_PAN_MODE, (int)FMOD_DSP_PAN_MODE_SURROUND);
			PanDsp->setParameterFloat(FMOD_DSP_PAN_3D_PAN_BLEND, 1.0f);

			Update3DPosition();
		}
		else
		{
			UE_LOG(OdinFmodAdapter, Error, TEXT("OdinFmodAdapter[%s]: failed to add pan DSP, voice plays non-positional"), *GetPathName());
			PanDsp->release();
			PanDsp = nullptr;
		}
	}

	UpdateAttenuationSettings();

	// The decoder may have been assigned before the channel existed.
	UpdateChannelFrequency();

	ApplyActiveState();
}

void UOdinFmodAdapter::ApplyActiveState()
{
	if (!Channel) return;

	if (IsActive())
	{
		Update3DPosition();
	}
	Channel->setPaused(!IsActive());
}

void UOdinFmodAdapter::ReleaseFmodResources()
{
	if (Channel)
	{
		Channel->stop();
		Channel = nullptr;
	}
	if (PanDsp)
	{
		PanDsp->release();
		PanDsp = nullptr;
	}
	if (OdinDsp)
	{
		// release() synchronizes with the mixer, so the callback won't run on this object afterwards.
		OdinDsp->release();
		OdinDsp = nullptr;
	}
	if (VoiceBus)
	{
		VoiceBus->unlockChannelGroup();
		VoiceBus = nullptr;
	}
}

void UOdinFmodAdapter::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (IsActive())
	{
		Update3DPosition();
	}

	// Keeps the decoder drained if FMOD stops pulling the channel (virtualized or paused). No-op otherwise.
	if (SoundGenerator && bHasDecoder)
	{
		SoundGenerator->CatchUpToRealTime();
	}
}

void UOdinFmodAdapter::GenerateVoice(float* OutAudio, int32 NumFrames)
{
	// Runs on the FMOD mixer thread, no UObject access here.
	if (!SoundGenerator || !bHasDecoder)
	{
		FMemory::Memzero(OutAudio, sizeof(float) * NumFrames);
		if (!bLoggedMissingDecoder.Exchange(true))
		{
			UE_LOG(OdinFmodAdapter, Warning, TEXT("OdinFmodAdapter: DSP callback is active but no decoder is assigned (Frames=%d)"), NumFrames);
		}
		return;
	}

	// OnGenerateAudio leaves the buffer untouched if it can't read the decoder, so clear it first.
	const int32 NumChannels = DecoderChannels;
	if (NumChannels == 1)
	{
		FMemory::Memzero(OutAudio, sizeof(float) * NumFrames);
		SoundGenerator->OnGenerateAudio(OutAudio, NumFrames);
		return;
	}

	const int32 NumSamples = NumFrames * NumChannels;
	if (DecodeBuffer.Num() < NumSamples)
	{
		DecodeBuffer.SetNumUninitialized(NumSamples);
	}
	FMemory::Memzero(DecodeBuffer.GetData(), sizeof(float) * NumSamples);
	SoundGenerator->OnGenerateAudio(DecodeBuffer.GetData(), NumSamples);

	// The DSP outputs mono, the pan DSP spatializes it.
	const float Scale = 1.0f / NumChannels;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		float Sum = 0.0f;
		for (int32 Ch = 0; Ch < NumChannels; ++Ch)
		{
			Sum += DecodeBuffer[Frame * NumChannels + Ch];
		}
		OutAudio[Frame] = Sum * Scale;
	}
}
