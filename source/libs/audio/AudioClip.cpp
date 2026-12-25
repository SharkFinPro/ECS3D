#include "AudioClip.h"
#include <Log.h>
#include <array>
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

    [[nodiscard]] AudioClipHandle decode()
    {
      ma_uint32 channels = 0;
      ma_uint32 sampleRate = 0;

      if (!m_open || ma_decoder_get_data_format(&m_decoder, nullptr, &channels, &sampleRate, nullptr, 0) != MA_SUCCESS
          || channels == 0 || sampleRate == 0)
      {
        return nullptr;
      }

      // Read in chunks: the length a header declares is not trusted, and some formats declare none.
      constexpr ma_uint64 chunkFrames = 4096;
      std::vector<float> chunk(chunkFrames * channels);
      std::vector<float> samples;
      ma_uint64 framesRead = 0;

      do
      {
        framesRead = 0;
        ma_decoder_read_pcm_frames(&m_decoder, chunk.data(), chunkFrames, &framesRead);
        samples.insert(samples.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(framesRead * channels));
      } while (framesRead == chunkFrames);

      if (samples.empty())
      {
        return nullptr;
      }

      // A float file can hold NaN or infinity, which would poison the whole mix.
      for (float& sample : samples)
      {
        sample = std::isfinite(sample) ? sample : 0.0f;
      }

      return std::make_shared<const AudioClip>(std::move(samples), channels, sampleRate);
    }

  private:
    ma_decoder m_decoder{};
    bool m_open = false;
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

AudioClipHandle loadAudioClip(const std::filesystem::path& path)
{
  try
  {
    std::error_code error;
    if (std::filesystem::is_regular_file(path, error))
    {
      if (auto clip = Decoder(path).decode())
      {
        return clip;
      }
    }

    Log::error(LogCategory::assets, "Could not load the audio file '" + printable(path) + "'");
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::assets, std::string("Could not load an audio file: ") + e.what());
  }

  return nullptr;
}
