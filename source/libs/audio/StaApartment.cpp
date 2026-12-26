#include "StaApartment.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>

StaApartment::StaApartment()
  : m_entered(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
{}

StaApartment::~StaApartment()
{
  if (m_entered)
  {
    CoUninitialize();
  }
}
#else
StaApartment::StaApartment() = default;

StaApartment::~StaApartment() = default;
#endif
