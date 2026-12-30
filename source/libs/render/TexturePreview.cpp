#include "TexturePreview.h"
#include <Log.h>
#include <exception>
#include <utility>

TexturePreview::TexturePreview(TextureThumbnails::PageLoader loader, std::function<Clock::time_point()> now)
  : m_loader(std::move(loader)), m_now(std::move(now))
{}

TexturePreview::~TexturePreview()
{
  releaseCopy();
}

std::uint64_t TexturePreview::show(const Source& source, const std::uint64_t sceneTexture)
{
  m_shown = true;

  if (m_source != source)
  {
    releaseCopy();
    m_source = source;
    m_since = m_now();
    m_failed = false;
  }

  if (sceneTexture != 0)
  {
    releaseCopy();
    // The scene's texture is also missing for a frame when the assets reload, which is no reason to load a copy.
    m_since = m_now();
    return sceneTexture;
  }

  if (m_copy == 0 && !m_failed && m_now() - m_since >= restDelay)
  {
    loadCopy();
  }

  return m_copy == 0 ? 0 : m_loader.drawnId(m_copy);
}

void TexturePreview::endFrame()
{
  if (!m_shown)
  {
    releaseCopy();
    m_source.reset();
  }

  m_shown = false;
}

void TexturePreview::loadCopy()
{
  try
  {
    m_copy = m_loader.load(m_source->file);
  }
  catch (const std::exception& e)
  {
    Log::warn(LogCategory::editor, std::string("Could not load a texture preview: ") + e.what());
  }

  m_failed = m_copy == 0;
}

void TexturePreview::releaseCopy()
{
  if (m_copy != 0)
  {
    m_loader.release(m_copy);
    m_copy = 0;
  }
}
