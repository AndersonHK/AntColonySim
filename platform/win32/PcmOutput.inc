struct PcmPlayer::Output {
    static StartResult playbackFailure(HRESULT result) noexcept {
        return result == XAUDIO2_E_DEVICE_INVALIDATED ? StartResult::DeviceLost : StartResult::Failed;
    }

    struct Voice {
        IXAudio2SourceVoice* handle{};
        std::vector<std::uint8_t> samples;

        ~Voice() { stop(); }

        void stop() noexcept {
            if (handle) {
                // DestroyVoice waits until the audio thread releases sample storage.
                handle->DestroyVoice();
                handle = nullptr;
            }
            std::vector<std::uint8_t>().swap(samples);
        }

        [[nodiscard]] bool active() const noexcept {
            if (!handle) return false;
            XAUDIO2_VOICE_STATE state{};
            handle->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            return state.BuffersQueued != 0;
        }
    };

    CO_MTA_USAGE_COOKIE comUsage{};
    IXAudio2* engine{};
    IXAudio2MasteringVoice* masteringVoice{};
    std::array<Voice, channelCount> voices;
    float appliedGain{};

    ~Output() {
        for (auto& voice : voices) voice.stop();
        if (masteringVoice) masteringVoice->DestroyVoice();
        if (engine) engine->Release();
        if (comUsage) CoDecrementMTAUsage(comUsage);
    }

    [[nodiscard]] bool open(unsigned volumePercent) noexcept {
        return SUCCEEDED(CoIncrementMTAUsage(&comUsage)) &&
               SUCCEEDED(XAudio2Create(&engine)) &&
               SUCCEEDED(engine->CreateMasteringVoice(&masteringVoice)) &&
               setVolumePercent(volumePercent);
    }

    [[nodiscard]] bool setVolumePercent(unsigned percent) noexcept {
        return audio_detail::applyMasterGain(*masteringVoice, audio_detail::linearMasterGain(percent),
                                            XAUDIO2_COMMIT_NOW, appliedGain);
    }

    [[nodiscard]] StartResult start(std::size_t index, std::uint32_t sampleRate, std::vector<std::uint8_t> clip) noexcept {
        Voice next;
        next.samples = std::move(clip);

        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 1;
        format.nSamplesPerSec = sampleRate;
        format.nAvgBytesPerSec = sampleRate;
        format.nBlockAlign = 1;
        format.wBitsPerSample = 8;
        XAUDIO2_SEND_DESCRIPTOR destination{0, masteringVoice};
        const XAUDIO2_VOICE_SENDS sends{1, &destination};
        auto result = engine->CreateSourceVoice(&next.handle, &format, 0, XAUDIO2_DEFAULT_FREQ_RATIO,
                                                nullptr, &sends);
        if (FAILED(result)) return playbackFailure(result);

        XAUDIO2_BUFFER buffer{};
        buffer.Flags = XAUDIO2_END_OF_STREAM;
        buffer.AudioBytes = static_cast<UINT32>(next.samples.size());
        buffer.pAudioData = next.samples.data();
        result = next.handle->SubmitSourceBuffer(&buffer);
        if (FAILED(result)) return playbackFailure(result);
        result = next.handle->Start();
        if (FAILED(result)) return playbackFailure(result);

        auto& previous = voices[index];
        std::swap(previous.handle, next.handle);
        previous.samples.swap(next.samples);
        return StartResult::Played;
    }
};
