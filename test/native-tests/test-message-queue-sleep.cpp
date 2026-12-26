//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Regression test for Defect 6: finite waits in bin/agni/MessageQueue.h must
// never pass Win32 Sleep(INFINITE) (0xFFFFFFFF).
//
// Build:
//   clang++ -std=gnu++17 -O2 -I. test/native-tests/test-message-queue-sleep.cpp \
//     -o /tmp/test-message-queue-sleep

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

using DWORD = uint32_t;
using LPCSTR = const char*;
using HRESULT = int32_t;
using JsValueRef = void*;
constexpr HRESULT S_OK = 0;
constexpr DWORD INFINITE = 0xFFFFFFFFu;
#define Assert(x) assert(x)

namespace ChakraRTInterface {
inline void JsTTDNotifyYield() {}
}

static unsigned long long g_fake_tick_us = 1000ULL * 1000ULL;
static std::vector<DWORD> g_sleeps;
static bool g_simulate_early_wake = false;
static bool g_early_woke_once = false;

#define CH_MESSAGE_QUEUE_NOW_US() (g_fake_tick_us)
static void Sleep(DWORD ms) {
  g_sleeps.push_back(ms);
  if (ms == INFINITE) {
    // Do not hang in test; record and stop.
    g_fake_tick_us += (1ULL << 40) * 1000ULL;
    return;
  }
  if (g_simulate_early_wake && !g_early_woke_once && ms >= 2) {
    // Simulate Windows 15.625 ms early timer wakeup (0.5 ms short).
    g_early_woke_once = true;
    g_fake_tick_us += static_cast<unsigned long long>(ms) * 1000ULL - 500ULL;
    return;
  }
  g_fake_tick_us += static_cast<unsigned long long>(ms) * 1000ULL;
}

#include "bin/agni/MessageQueue.h"

std::atomic<unsigned int> MessageBase::s_messageCount{0};

struct TestMsg : public MessageBase {
  explicit TestMsg(unsigned int delay) : MessageBase(delay) {}
  HRESULT Call(LPCSTR) override { return S_OK; }
};

int main() {
  // 1. Finite UINT32_MAX delay must never pass Win32 Sleep(INFINITE).
  MessageQueue q;
  q.InsertSorted(new TestMsg(std::numeric_limits<uint32_t>::max()));
  MessageBase* m = q.PopAndWait();
  delete m;

  bool saw_infinite = false;
  unsigned long long total_slept = 0;
  for (DWORD s : g_sleeps) {
    if (s == INFINITE) saw_infinite = true;
    total_slept += s;
  }
  std::printf("sleep_calls=%zu saw_infinite=%d total_slept=%llu\n",
              g_sleeps.size(), saw_infinite ? 1 : 0, total_slept);
  for (size_t i = 0; i < g_sleeps.size(); ++i) {
    std::printf("  sleep[%zu]=0x%08x (%u)\n", i, g_sleeps[i], g_sleeps[i]);
  }
  if (saw_infinite) {
    std::printf("FAIL: Sleep(INFINITE) called for finite delay\n");
    return 1;
  }
  if (total_slept != std::numeric_limits<uint32_t>::max()) {
    std::printf("FAIL: total_slept=%llu != UINT32_MAX\n", total_slept);
    return 1;
  }

  // 2. Early Sleep wakeup must loop until monotonic deadline passes.
  g_sleeps.clear();
  g_fake_tick_us = 2000ULL * 1000ULL;
  g_simulate_early_wake = true;
  g_early_woke_once = false;
  const unsigned long long start_us = g_fake_tick_us;
  q.InsertSorted(new TestMsg(10));
  MessageBase* m2 = q.PopAndWait();
  delete m2;
  if (g_sleeps.size() < 2 || g_fake_tick_us < start_us + 10000ULL) {
    std::printf("FAIL: early wake did not re-sleep until deadline (calls=%zu elapsed_us=%llu)\n",
                g_sleeps.size(), g_fake_tick_us - start_us);
    return 1;
  }
  std::printf("PASS: finite wait never passed Sleep(INFINITE) and re-slept on early wake\n");
  return 0;
}
