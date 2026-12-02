struct PcmPlayer::Output {
    struct Voice {
        void stop() noexcept {}
        [[nodiscard]] bool active() const noexcept { return false; }
    };

    std::array<Voice, channelCount> voices;
    float appliedGain{};

    [[nodiscard]] bool open(unsigned) noexcept { return false; }
    [[nodiscard]] bool setVolumePercent(unsigned) noexcept { return false; }
    [[nodiscard]] StartResult start(std::size_t, std::uint32_t,
                                   std::vector<std::uint8_t>) noexcept {
        return StartResult::Failed;
    }
};
