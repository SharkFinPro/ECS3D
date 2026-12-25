#ifndef AUDIOTESTHELPERS_H
#define AUDIOTESTHELPERS_H

#include <AudioEngine.h>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <vector>

namespace audioFixtures {
  inline constexpr std::uint32_t sampleRate = 48000;

  struct Level {
    float left = 0.0f;
    float right = 0.0f;
  };

  inline void append(std::string& bytes, const std::uint32_t value, const int count)
  {
    for (int i = 0; i < count; ++i)
    {
      bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
  }

  inline void writeBytes(const std::filesystem::path& path, const std::string& bytes)
  {
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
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

    writeBytes(path, bytes);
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

  inline void appendBigEndian(std::string& bytes, const std::uint64_t value, const int count)
  {
    for (int i = count - 1; i >= 0; --i)
    {
      bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
  }

  // The unreflected, zero-initialized CRC that FLAC uses for both its checksums.
  inline std::uint32_t flacCrc(const std::string& bytes, const std::uint32_t polynomial, const int bits)
  {
    std::uint32_t crc = 0;
    for (const char byte : bytes)
    {
      crc ^= static_cast<std::uint32_t>(static_cast<unsigned char>(byte)) << (bits - 8);
      for (int i = 0; i < 8; ++i)
      {
        crc = (crc << 1) ^ ((crc >> (bits - 1)) & 1 ? polynomial : 0);
      }
    }

    return crc & ((1u << bits) - 1);
  }

  // A 16-bit stereo FLAC of one frame that holds each channel constant.
  inline void writeFlac(const std::filesystem::path& path, const std::int16_t left, const std::int16_t right,
                        const std::uint16_t blockFrames)
  {
    std::string bytes = "fLaC";
    appendBigEndian(bytes, 0x80000022, 4);  // last metadata block: STREAMINFO, 34 bytes
    appendBigEndian(bytes, blockFrames, 2);
    appendBigEndian(bytes, blockFrames, 2);
    appendBigEndian(bytes, 0, 6);  // frame sizes unknown
    // 20 bits of rate, 3 of channels - 1, 5 of bits per sample - 1, 36 of total frames.
    appendBigEndian(bytes, (std::uint64_t{ sampleRate } << 44) | (1ull << 41) | (15ull << 36) | blockFrames, 8);
    bytes.append(16, '\0');  // no MD5

    // Frame sync, then a 16-bit block size at 48 kHz, two independent 16-bit channels, frame number 0.
    std::string frame = { '\xFF', '\xF8', '\x7A', '\x18', '\0' };
    appendBigEndian(frame, blockFrames - 1u, 2);
    appendBigEndian(frame, flacCrc(frame, 0x07, 8), 1);
    for (const std::int16_t value : { left, right })
    {
      frame.push_back('\0');  // constant subframe
      appendBigEndian(frame, static_cast<std::uint16_t>(value), 2);
    }
    appendBigEndian(frame, flacCrc(frame, 0x8005, 16), 2);

    writeBytes(path, bytes + frame);
  }

  // MPEG1 Layer III frames at 128 kbps, 44.1 kHz stereo, whose all-zero contents decode to silence.
  inline void writeSilentMp3(const std::filesystem::path& path, const int frameCount)
  {
    std::string frame = { '\xFF', '\xFB', '\x90', '\0' };
    frame.resize(417, '\0');

    std::string bytes;
    for (int i = 0; i < frameCount; ++i)
    {
      bytes += frame;
    }

    writeBytes(path, bytes);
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

  inline std::vector<float> render(AudioEngine& engine, const std::size_t frames)
  {
    std::vector<float> output(frames * 2);
    engine.renderFrames(output);
    return output;
  }

  // RMS per channel of the next tenth of a second, after skipping the ramp miniaudio puts on a gain change.
  inline Level measure(AudioEngine& engine)
  {
    render(engine, 1024);
    const std::vector<float> output = render(engine, sampleRate / 10);
    double left = 0.0;
    double right = 0.0;

    for (std::size_t i = 0; i < output.size(); i += 2)
    {
      left += static_cast<double>(output[i]) * output[i];
      right += static_cast<double>(output[i + 1]) * output[i + 1];
    }

    const auto frames = static_cast<double>(output.size() / 2);
    return { static_cast<float>(std::sqrt(left / frames)), static_cast<float>(std::sqrt(right / frames)) };
  }

  // An engine with no device and a one second tone.
  class AudioTest : public AudioFileTest {
  protected:
    void SetUp() override
    {
      AudioFileTest::SetUp();
      writeTone(m_directory / "tone.wav", 1.0f);
      m_tone = m_engine.loadClip(m_directory / "tone.wav");
      ASSERT_TRUE(m_tone);
    }

    AudioEngine m_engine{ AudioEngineConfig{ AudioOutput::none, sampleRate, 2 } };
    AudioClipHandle m_tone;
  };
}

#endif  // AUDIOTESTHELPERS_H
