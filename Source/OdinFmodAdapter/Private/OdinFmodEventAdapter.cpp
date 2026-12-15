// Fill out your copyright notice in the Description page of Project Settings.

#include "OdinFmodEventAdapter.h"
#include "OdinFmodAdapterModule.h"
#include "FMODEvent.h"
#include "FMODStudioModule.h"
#include "FMODUtils.h"
#include "OdinAudio/OdinDecoder.h"
#include "OdinAudio/OdinSoundGenerator.h"

/**
 * Everything the FMOD callbacks need. Event instances and FMOD stream sounds hold their own reference,
 * so this outlives the component until FMOD has destroyed them.
 */
struct FOdinFmodDecoderPlayback
{
	// Set once before the first event starts and never replaced.
	TSharedPtr<FOdinSoundGenerator, ESPMode::ThreadSafe> Generator;
	FMOD::System* CoreSystem = nullptr;

	TAtomic<bool> bHasDecoder { false };
	// Format of the next FMOD stream sound. Read when the event creates its programmer sound.
	TAtomic<int32> Channels { 1 };
	TAtomic<int32> SampleRate { 48000 };
	TAtomic<int32> BufferMs { 40 };
};

using FOdinFmodDecoderPlaybackRef = TSharedPtr<FOdinFmodDecoderPlayback, ESPMode::ThreadSafe>;

void UOdinFmodEventAdapter::EnsurePlayback()
{
	if (!Playback)
	{
		Playback = MakeShared<FOdinFmodDecoderPlayback, ESPMode::ThreadSafe>();
		Playback->Generator = MakeShared<FOdinSoundGenerator, ESPMode::ThreadSafe>();
	}
}

void UOdinFmodEventAdapter::AssignOdinDecoder(UOdinDecoder* Decoder)
{
	EnsurePlayback();

	if (nullptr == Decoder)
	{
		Playback->bHasDecoder = false;
		Playback->Generator->SetOdinDecoder(nullptr);
		PlaybackDecoder = nullptr;
		UE_LOG(OdinFmodAdapter, Log, TEXT("OdinFmodEventAdapter[%s]: decoder detached"), *GetPathName());
		return;
	}

	PlaybackDecoder = Decoder;

	const int32 NewChannels = Decoder->bStereo ? 2 : 1;
	const bool bFormatChanged = Playback->Channels != NewChannels || Playback->SampleRate != Decoder->SampleRate;
	Playback->Channels = NewChannels;
	Playback->SampleRate = Decoder->SampleRate;

	Playback->Generator->SetOdinDecoder(Decoder);
	Playback->bHasDecoder = true;

	UE_LOG(OdinFmodAdapter, Log, TEXT("OdinFmodEventAdapter[%s]: decoder assigned (Decoder=%s, SampleRate=%d, Channels=%d)"),
		*GetPathName(), *Decoder->GetPathName(), Decoder->SampleRate, NewChannels);

	// The FMOD stream sound's format is fixed when it's created, so a running event has to restart to pick up the new one.
	if (bFormatChanged && Instance)
	{
		ReleaseEvent();
		StartEvent();
	}
}

void UOdinFmodEventAdapter::SetParameter(FName Name, float Value)
{
	Parameters.Add(Name, Value);

	if (Instance && Instance->setParameterByName(TCHAR_TO_UTF8(*Name.ToString()), Value) != FMOD_OK)
	{
		UE_LOG(OdinFmodAdapter, Warning, TEXT("OdinFmodEventAdapter[%s]: failed to set parameter '%s'"), *GetPathName(), *Name.ToString());
	}
}

void UOdinFmodEventAdapter::BeginPlay()
{
	Super::BeginPlay();

	StartEvent();
}

void UOdinFmodEventAdapter::StartEvent()
{
	FMOD::Studio::System* System = IFMODStudioModule::Get().GetStudioSystem(EFMODSystemContext::Runtime);
	if (!System)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("OdinFmodEventAdapter[%s]: no FMOD Studio runtime system"), *GetPathName());
		return;
	}
	if (!Event)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("OdinFmodEventAdapter[%s]: no FMOD event set"), *GetPathName());
		return;
	}

	FMOD::Studio::EventDescription* Description = IFMODStudioModule::Get().GetEventDescription(Event, EFMODSystemContext::Runtime);
	if (!Description || Description->createInstance(&Instance) != FMOD_OK)
	{
		UE_LOG(OdinFmodAdapter, Error, TEXT("OdinFmodEventAdapter[%s]: failed to create an instance of '%s'"), *GetPathName(), *Event->GetName());
		Instance = nullptr;
		return;
	}

	EnsurePlayback();
	System->getCoreSystem(&Playback->CoreSystem);
	// The property limits only apply to editor input, so values saved with older limits are clamped here.
	Playback->BufferMs = FMath::Clamp(StreamBufferMs, 20, 80);

	// Freed in the DESTROYED callback.
	Instance->setUserData(new FOdinFmodDecoderPlaybackRef(Playback));
	Instance->setCallback(&UOdinFmodEventAdapter::EventCallback,
		FMOD_STUDIO_EVENT_CALLBACK_CREATE_PROGRAMMER_SOUND | FMOD_STUDIO_EVENT_CALLBACK_DESTROY_PROGRAMMER_SOUND | FMOD_STUDIO_EVENT_CALLBACK_DESTROYED);

	for (const TPair<FName, float>& Parameter : Parameters)
	{
		if (Instance->setParameterByName(TCHAR_TO_UTF8(*Parameter.Key.ToString()), Parameter.Value) != FMOD_OK)
		{
			UE_LOG(OdinFmodAdapter, Warning, TEXT("OdinFmodEventAdapter[%s]: failed to set parameter '%s'"), *GetPathName(), *Parameter.Key.ToString());
		}
	}

	Update3DAttributes();
	Instance->start();

	// Stays paused if the component starts inactive.
	ApplyActiveState();
}

void UOdinFmodEventAdapter::ReleaseEvent()
{
	if (Instance)
	{
		if (Instance->isValid())
		{
			// The FMOD stream sound is released in the DESTROY_PROGRAMMER_SOUND callback once FMOD is done with it.
			Instance->stop(FMOD_STUDIO_STOP_IMMEDIATE);
			Instance->release();
		}
		Instance = nullptr;
	}
}

void UOdinFmodEventAdapter::ReleaseFmodResources()
{
	ReleaseEvent();
}

void UOdinFmodEventAdapter::ApplyActiveState()
{
	if (!Instance) return;

	if (IsActive())
	{
		Update3DAttributes();
	}
	Instance->setPaused(!IsActive());
}

void UOdinFmodEventAdapter::Update3DAttributes()
{
	if (!Instance) return;

	FMOD_3D_ATTRIBUTES Attributes = { 0 };
	FMODUtils::Assign(Attributes, GetComponentTransform());
	Attributes.velocity = FMODUtils::ConvertWorldVector(GetVoiceVelocity());
	Instance->set3DAttributes(&Attributes);
}

void UOdinFmodEventAdapter::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (IsActive())
	{
		Update3DAttributes();
	}

	if (!Playback || !Playback->bHasDecoder) return;

	// Keep the decoder drained while FMOD doesn't pull the stream sound (paused, virtualized or not started).
	// While it plays this isn't needed. The generator catches up by itself in OnGenerateAudio if FMOD's last read was more than 100 ms ago,
	// which is also why StreamBufferMs has to stay below that.
	bool bPulling = false;
	if (Instance && Instance->isValid())
	{
		FMOD_STUDIO_PLAYBACK_STATE State = FMOD_STUDIO_PLAYBACK_STOPPED;
		bool bPaused = false;
		bool bVirtual = false;
		Instance->getPlaybackState(&State);
		Instance->getPaused(&bPaused);
		Instance->isVirtual(&bVirtual);
		bPulling = State == FMOD_STUDIO_PLAYBACK_PLAYING && !bPaused && !bVirtual;
	}
	if (!bPulling)
	{
		Playback->Generator->CatchUpToRealTime();
	}
}

FMOD_RESULT F_CALL UOdinFmodEventAdapter::EventCallback(FMOD_STUDIO_EVENT_CALLBACK_TYPE Type, FMOD_STUDIO_EVENTINSTANCE* Event, void* Parameters)
{
	// Runs on FMOD's Studio thread.
	FMOD::Studio::EventInstance* EventInstance = reinterpret_cast<FMOD::Studio::EventInstance*>(Event);
	void* UserData = nullptr;
	EventInstance->getUserData(&UserData);
	FOdinFmodDecoderPlaybackRef* PlaybackRef = static_cast<FOdinFmodDecoderPlaybackRef*>(UserData);

	if (Type == FMOD_STUDIO_EVENT_CALLBACK_CREATE_PROGRAMMER_SOUND)
	{
		if (!PlaybackRef) return FMOD_OK;
		FMOD_STUDIO_PROGRAMMER_SOUND_PROPERTIES* Props = static_cast<FMOD_STUDIO_PROGRAMMER_SOUND_PROPERTIES*>(Parameters);
		const FOdinFmodDecoderPlayback& DecoderPlayback = **PlaybackRef;

		const int32 Channels = DecoderPlayback.Channels;
		const int32 SampleRate = DecoderPlayback.SampleRate;

		// FMOD resamples the sound to the mixer rate, so any decoder sample rate works.
		FMOD_CREATESOUNDEXINFO ExInfo = {};
		ExInfo.cbsize = sizeof(FMOD_CREATESOUNDEXINFO);
		ExInfo.numchannels = Channels;
		ExInfo.defaultfrequency = SampleRate;
		ExInfo.format = FMOD_SOUND_FORMAT_PCMFLOAT;
		ExInfo.decodebuffersize = FMath::Max(64, SampleRate * DecoderPlayback.BufferMs / 1000);
		// Only sets the loop length, the sound plays whatever the decoder delivers.
		// The programmer instrument needs Loop Instrument enabled in FMOD Studio. FMOD_LOOP_NORMAL alone has no effect there,
		// and without the toggle the event stops for good after this length (10 seconds).
		ExInfo.length = SampleRate * Channels * sizeof(float) * 10;
		ExInfo.pcmreadcallback = &UOdinFmodEventAdapter::PcmReadCallback;
		// Freed in the DESTROY_PROGRAMMER_SOUND callback after the sound is released.
		ExInfo.userdata = new FOdinFmodDecoderPlaybackRef(*PlaybackRef);

		FMOD::Sound* Sound = nullptr;
		if (!DecoderPlayback.CoreSystem
			|| DecoderPlayback.CoreSystem->createSound(nullptr, FMOD_OPENUSER | FMOD_CREATESTREAM | FMOD_LOOP_NORMAL, &ExInfo, &Sound) != FMOD_OK)
		{
			delete static_cast<FOdinFmodDecoderPlaybackRef*>(ExInfo.userdata);
			UE_LOG(OdinFmodAdapter, Error, TEXT("OdinFmodEventAdapter: failed to create the FMOD stream sound"));
			return FMOD_OK;
		}

		Props->sound = reinterpret_cast<FMOD_SOUND*>(Sound);
		Props->subsoundIndex = -1;
	}
	else if (Type == FMOD_STUDIO_EVENT_CALLBACK_DESTROY_PROGRAMMER_SOUND)
	{
		FMOD_STUDIO_PROGRAMMER_SOUND_PROPERTIES* Props = static_cast<FMOD_STUDIO_PROGRAMMER_SOUND_PROPERTIES*>(Parameters);
		FMOD::Sound* Sound = reinterpret_cast<FMOD::Sound*>(Props->sound);
		if (Sound)
		{
			void* SoundUserData = nullptr;
			Sound->getUserData(&SoundUserData);
			// Waits for the stream thread, so the read callback won't run again afterwards.
			Sound->release();
			delete static_cast<FOdinFmodDecoderPlaybackRef*>(SoundUserData);
		}
	}
	else if (Type == FMOD_STUDIO_EVENT_CALLBACK_DESTROYED)
	{
		EventInstance->setUserData(nullptr);
		delete PlaybackRef;
	}

	return FMOD_OK;
}

FMOD_RESULT F_CALL UOdinFmodEventAdapter::PcmReadCallback(FMOD_SOUND* Sound, void* Data, unsigned int DataLength)
{
	// Runs on FMOD's stream thread. DataLength is in bytes.
	FMemory::Memzero(Data, DataLength);

	void* UserData = nullptr;
	reinterpret_cast<FMOD::Sound*>(Sound)->getUserData(&UserData);
	const FOdinFmodDecoderPlaybackRef* PlaybackRef = static_cast<FOdinFmodDecoderPlaybackRef*>(UserData);
	if (!PlaybackRef || !(*PlaybackRef)->bHasDecoder)
	{
		return FMOD_OK;
	}

	(*PlaybackRef)->Generator->OnGenerateAudio(static_cast<float*>(Data), static_cast<int32>(DataLength / sizeof(float)));
	return FMOD_OK;
}
