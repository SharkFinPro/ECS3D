#ifndef AUDIOTESTHELPERS_H
#define AUDIOTESTHELPERS_H

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>

namespace audioFixtures {
  inline constexpr std::uint32_t sampleRate = 48000;

  inline void append(std::string& bytes, const std::uint32_t value, const int count)
  {
    for (int i = 0; i < count; ++i)
    {
      bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
  }

  // format is 1 for PCM16 or 3 for 32-bit float; data holds the samples already encoded that way.
  inline void writeWav(const std::filesystem::path& path, const std::uint16_t format, const std::uint16_t channels,
                       const std::uint32_t rate, const std::string& data)
  {
    const std::uint32_t sampleBytes = format == 1 ? 2 : 4;
    std::string bytes = "RIFF";
    append(bytes, static_cast<std::uint32_t>(36 + data.size()), 4);
    bytes += "WAVEfmt ";
    append(bytes, 16, 4);
    append(bytes, format, 2);
    append(bytes, channels, 2);
    append(bytes, rate, 4);
    append(bytes, rate * channels * sampleBytes, 4);
    append(bytes, channels * sampleBytes, 2);
    append(bytes, sampleBytes * 8, 2);
    bytes += "data";
    append(bytes, static_cast<std::uint32_t>(data.size()), 4);
    bytes += data;

    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  }

  // A 440 Hz sine at a quarter of full scale.
  inline void writeTone(const std::filesystem::path& path, const float seconds, const std::uint16_t channels = 1,
                        const std::uint32_t rate = sampleRate)
  {
    const auto frames = static_cast<std::uint32_t>(std::lround(seconds * static_cast<float>(rate)));
    std::string data;

    for (std::uint32_t frame = 0; frame < frames; ++frame)
    {
      const double phase = 2.0 * 3.14159265358979 * 440.0 * frame / rate;
      const auto sample = static_cast<std::int16_t>(std::lround(8192.0 * std::sin(phase)));

      for (std::uint16_t channel = 0; channel < channels; ++channel)
      {
        append(data, static_cast<std::uint16_t>(sample), 2);
      }
    }

    writeWav(path, 1, channels, rate, data);
  }

  // A temp folder of its own for each test.
  class AudioFileTest : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto* info = testing::UnitTest::GetInstance()->current_test_info();
      m_directory = std::filesystem::temp_directory_path() /
        ("ecs3d_audio_" + std::string(info->name()) + "_" + std::to_string(std::random_device{}()));
      std::filesystem::create_directories(m_directory);
    }

    void TearDown() override
    {
      std::error_code error;
      std::filesystem::remove_all(m_directory, error);
    }

    std::filesystem::path m_directory;
  };
}

#endif  // AUDIOTESTHELPERS_H
