#include "AudioClip.h"
#include <Log.h>
#include <cmath>
#include <exception>
#include <string>
#include <system_error>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#endif
#include <miniaudio.h>

namespace {
  class Decoder {
  public:
    explicit Decoder(const std::filesystem::path& path)
    {
      const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);

#ifdef _WIN32
      m_open = ma_decoder_init_file_w(path.c_str(), &config, &m_decoder) == MA_SUCCESS;
#else
      m_open = ma_decoder_init_file(path.c_str(), &config, &m_decoder) == MA_SUCCESS;
#endif
    }

    ~Decoder()
    {
      if (m_open)
      {
        ma_decoder_uninit(&m_decoder);
      }
    }

    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    [[nodiscard]] AudioClipHandle decode(const std::size_t maxSamples)
    {
      ma_uint32 channels = 0;
      ma_uint32 sampleRate = 0;

      if (!m_open || ma_decoder_get_data_format(&m_decoder, nullptr, &channels, &sampleRate, nullptr, 0) != MA_SUCCESS
          || channels == 0 || sampleRate == 0)
      {
        return nullptr;
      }

      std::vector<float> samples = readSamples(channels, maxSamples);
      if (samples.empty())
      {
        return nullptr;
      }

      // A float file can hold NaN or infinity, which would poison the whole mix.
      for (float& sample : samples)
      {
        sample = std::isfinite(sample) ? sample : 0.0f;
      }

      // The clip keeps the buffer for its whole life.
      samples.shrink_to_fit();

      return std::make_shared<const AudioClip>(std::move(samples), channels, sampleRate);
    }

    [[nodiscard]] bool isTooLong() const
    {
      return m_tooLong;
    }

  private:
    // Read in chunks: the length a header declares is not trusted, and some formats declare none.
    [[nodiscard]] std::vector<float> readSamples(const ma_uint32 channels, const std::size_t maxSamples)
    {
      constexpr ma_uint64 chunkFrames = 4096;
      std::vector<float> chunk(chunkFrames * channels);
      std::vector<float> samples;
      ma_uint64 framesRead = 0;

      do
      {
        framesRead = 0;
        ma_decoder_read_pcm_frames(&m_decoder, chunk.data(), chunkFrames, &framesRead);
        const auto count = static_cast<std::size_t>(framesRead * channels);

        if (count > maxSamples - samples.size())
        {
          m_tooLong = true;
          return {};
        }

        samples.insert(samples.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(count));
      } while (framesRead == chunkFrames);

      return samples;
    }

    ma_decoder m_decoder{};
    bool m_open = false;
    bool m_tooLong = false;
  };

  std::string printable(const std::filesystem::path& path)
  {
    const std::u8string text = path.u8string();
    return { text.begin(), text.end() };
  }
}

AudioClip::AudioClip(std::vector<float> samples, const std::uint32_t channelCount, const std::uint32_t sampleRate)
  : m_samples(std::move(samples)), m_channelCount(channelCount), m_sampleRate(sampleRate)
{}

float AudioClip::durationSeconds() const
{
  return static_cast<float>(frameCount()) / static_cast<float>(m_sampleRate);
}

std::uint32_t AudioClip::channelCount() const
{
  return m_channelCount;
}

std::uint32_t AudioClip::sampleRate() const
{
  return m_sampleRate;
}

std::size_t AudioClip::frameCount() const
{
  return m_samples.size() / m_channelCount;
}

const float* AudioClip::samples() const
{
  return m_samples.data();
}

AudioClipHandle loadAudioClip(const std::filesystem::path& path, const std::size_t maxSamples)
{
  try
  {
    std::string reason;
    std::error_code error;
    if (std::filesystem::is_regular_file(path, error))
    {
      Decoder decoder(path);
      if (auto clip = decoder.decode(maxSamples))
      {
        return clip;
      }

      if (decoder.isTooLong())
      {
        reason = ": the sound is too long, over " + std::to_string(maxSamples) + " decoded samples";
      }
    }

    Log::error(LogCategory::assets, "Could not load the audio file '" + printable(path) + "'" + reason);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::assets, std::string("Could not load an audio file: ") + e.what());
  }

  return nullptr;
}
