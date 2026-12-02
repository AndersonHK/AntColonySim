struct PcmPlayer::Output {
    struct Voice {
        SDL_AudioStream* stream{};

        ~Voice() { stop(); }

        void stop() noexcept {
            if (stream) SDL_DestroyAudioStream(std::exchange(stream, nullptr));
        }

        [[nodiscard]] bool active() const noexcept {
            return stream && (SDL_GetAudioStreamQueued(stream) > 0 || SDL_GetAudioStreamAvailable(stream) > 0);
        }
    };

    std::array<Voice, channelCount> voices;
    SDL_AudioDeviceID device{};
    SDL_AudioSpec deviceFormat{};
    float appliedGain{};

    ~Output() {
        for (auto& voice : voices) voice.stop();
        if (device) SDL_CloseAudioDevice(device);
    }

    [[nodiscard]] bool open(unsigned percent) noexcept {
        if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0) return false;
        device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
        if (!device || !SDL_GetAudioDeviceFormat(device, &deviceFormat, nullptr)) return false;
        appliedGain = audio_detail::linearMasterGain(percent);
        return true;
    }

    [[nodiscard]] bool setVolumePercent(unsigned percent) noexcept {
        const auto gain = audio_detail::linearMasterGain(percent);
        for (auto& voice : voices) {
            if (voice.stream && !SDL_SetAudioStreamGain(voice.stream, gain)) return false;
        }
        appliedGain = gain;
        return true;
    }

    [[nodiscard]] StartResult start(std::size_t channel, std::uint32_t sampleRate,
                                    std::vector<std::uint8_t> clip) noexcept {
        if (clip.size() > 0x7fffffffU) return StartResult::Failed;
        const SDL_AudioSpec format{SDL_AUDIO_U8, 1, static_cast<int>(sampleRate)};
        Voice next;
        next.stream = SDL_CreateAudioStream(&format, &deviceFormat);
        if (!next.stream || !SDL_SetAudioStreamGain(next.stream, appliedGain) ||
            !SDL_PutAudioStreamData(next.stream, clip.data(), static_cast<int>(clip.size())) ||
            !SDL_FlushAudioStream(next.stream)) return StartResult::Failed;
        if (!SDL_BindAudioStream(device, next.stream)) return StartResult::DeviceLost;
        std::swap(voices[channel].stream, next.stream);
        return StartResult::Played;
    }
};
