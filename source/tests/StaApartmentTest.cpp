#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>

#include <gtest/gtest.h>
#include <StaApartment.h>

#include <optional>
#include <thread>

namespace {
  // Empty for a thread in no apartment.
  std::optional<APTTYPE> apartment()
  {
    APTTYPE type{};
    APTTYPEQUALIFIER qualifier{};
    if (FAILED(CoGetApartmentType(&type, &qualifier)) || qualifier == APTTYPEQUALIFIER_IMPLICIT_MTA)
    {
      return std::nullopt;
    }

    return type;
  }

  bool isSingleThreaded()
  {
    const auto type = apartment();
    return type == APTTYPE_STA || type == APTTYPE_MAINSTA;
  }
}

// Each runs on a thread of its own, so the test process's main thread keeps whatever apartment it has.
TEST(StaApartment, HoldsTheThreadAgainstAMultithreadedRequest)
{
  std::thread([] {
    {
      const StaApartment held;
      EXPECT_TRUE(isSingleThreaded());
      // What miniaudio does when it opens a device.
      EXPECT_EQ(CoInitializeEx(nullptr, COINIT_MULTITHREADED), RPC_E_CHANGED_MODE);
      EXPECT_TRUE(isSingleThreaded());
    }

    EXPECT_FALSE(apartment().has_value());
  }).join();
}

TEST(StaApartment, LeavesAnApartmentTheThreadAlreadyHas)
{
  std::thread([] {
    ASSERT_EQ(CoInitializeEx(nullptr, COINIT_MULTITHREADED), S_OK);
    {
      const StaApartment refused;
      EXPECT_EQ(apartment(), APTTYPE_MTA);
    }

    EXPECT_EQ(apartment(), APTTYPE_MTA);
    CoUninitialize();
  }).join();
}
#endif
