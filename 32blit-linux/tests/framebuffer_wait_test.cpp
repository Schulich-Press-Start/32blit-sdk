#include "framebuffer_wait.hpp"

#include <gtest/gtest.h>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <ctime>
#include <linux/fb.h>
#include <sys/ioctl.h>

namespace {
  uint64_t now_ns, resolution_ns, refresh_ns, sleep_ns;
  unsigned ioctl_calls, sleep_calls, fail_on_call;
  int failure_errno, last_fd;
  unsigned long last_request;
  uint32_t last_crtc;
  bool quantize_sleep;
  int sleep_failure_errno;

  class FramebufferWait : public testing::Test {
  protected:
    void SetUp() override {
      now_ns = sleep_ns = 0;
      resolution_ns = 10000000;
      refresh_ns = 16000000;
      ioctl_calls = sleep_calls = fail_on_call = 0;
      failure_errno = 0;
      last_fd = -1;
      last_request = last_crtc = 0;
      quantize_sleep = false;
      sleep_failure_errno = 0;
    }
  };
}

extern "C" int __real_clock_gettime(clockid_t, timespec *);
extern "C" int __real_clock_getres(clockid_t, timespec *);
extern "C" int __wrap_clock_gettime(clockid_t clock, timespec *time) {
  if(clock != CLOCK_MONOTONIC) return __real_clock_gettime(clock, time);
  *time = {time_t(now_ns / 1000000000), long(now_ns % 1000000000)};
  return 0;
}
extern "C" int __wrap_clock_getres(clockid_t clock, timespec *time) {
  if(clock != CLOCK_MONOTONIC) return __real_clock_getres(clock, time);
  *time = {time_t(resolution_ns / 1000000000), long(resolution_ns % 1000000000)};
  return 0;
}
extern "C" int __wrap_ioctl(int fd, unsigned long request, ...) {
  ++ioctl_calls;
  last_fd = fd;
  last_request = request;
  va_list args;
  va_start(args, request);
  last_crtc = *va_arg(args, uint32_t *);
  va_end(args);
  if(failure_errno && (!fail_on_call || fail_on_call == ioctl_calls)) {
    errno = failure_errno;
    return -1;
  }
  if(refresh_ns) now_ns += refresh_ns - now_ns % refresh_ns;
  return 0;
}
extern "C" int __wrap_nanosleep(const timespec *time, timespec *) {
  ++sleep_calls;
  sleep_ns = uint64_t(time->tv_sec) * 1000000000 + time->tv_nsec;
  if(sleep_failure_errno) {
    errno = sleep_failure_errno;
    return -1;
  }
  if(quantize_sleep)
    now_ns = ((now_ns + sleep_ns + resolution_ns - 1) / resolution_ns) * resolution_ns;
  else
    now_ns += sleep_ns;
  return 0;
}

TEST_F(FramebufferWait, HighResolutionKernelsKeepTimedSleepingWithoutProbingTheDisplay) {
  resolution_ns = 1;
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 0u);
  EXPECT_EQ(sleep_calls, 1u);
  EXPECT_EQ(sleep_ns, 500000u);
}

TEST_F(FramebufferWait, CoarseTimersUseAVblankEarlierThanTheirRoundedWake) {
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  now_ns = 43000000;
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 3u);
  EXPECT_EQ(sleep_calls, 0u);
  EXPECT_EQ(now_ns, 48000000u);
  EXPECT_EQ(last_fd, 7);
  EXPECT_EQ(last_request, FBIO_WAITFORVSYNC);
  EXPECT_EQ(last_crtc, 0u);
}

TEST_F(FramebufferWait, LateFramesKeepAnEarlierTimerRatherThanLosingAnotherRefresh) {
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  now_ns = 33000000;
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 2u);
  EXPECT_EQ(sleep_calls, 1u);
  EXPECT_EQ(sleep_ns, 500000u);
}

TEST_F(FramebufferWait, LongerTimerRequestsRoundUpByWholeKernelQuanta) {
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  now_ns = 33000000;
  wait.wait(15000);
  EXPECT_EQ(ioctl_calls, 3u);
  EXPECT_EQ(sleep_calls, 0u);
  EXPECT_EQ(now_ns, 48000000u);
}

TEST_F(FramebufferWait, UnsupportedDriversFallBackWithoutRepeatedIoctlFailures) {
  failure_errno = ENOTTY;
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  wait.wait(500);
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 1u);
  EXPECT_EQ(sleep_calls, 2u);
}

TEST_F(FramebufferWait, ADriverWithoutMeasuredVblankProgressCannotCauseAnIdleSpin) {
  refresh_ns = 0;
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 2u);
  EXPECT_EQ(sleep_calls, 1u);
}

TEST_F(FramebufferWait, InterruptedVblankReturnsWithoutRetryOrDisablingFutureWakes) {
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  now_ns = 43000000;
  fail_on_call = 3;
  failure_errno = EINTR;
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 3u);
  EXPECT_EQ(sleep_calls, 0u);
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 4u);
  EXPECT_EQ(sleep_calls, 0u);
}

TEST_F(FramebufferWait, RuntimeFailureDisablesVblankUntilTheDisplayIsReset) {
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  now_ns = 43000000;
  fail_on_call = 3;
  failure_errno = EIO;
  wait.wait(500);
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 3u);
  EXPECT_EQ(sleep_calls, 2u);
  failure_errno = 0;
  wait.reset(8);
  now_ns += 11000000;
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 6u);
  EXPECT_EQ(last_fd, 8);
}

TEST_F(FramebufferWait, ZeroDelayAndClosedDisplaysDoNotUseStaleDescriptors) {
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  wait.wait(0);
  EXPECT_EQ(ioctl_calls, 2u);
  EXPECT_EQ(sleep_calls, 0u);
  wait.reset();
  wait.wait(1234567);
  EXPECT_EQ(ioctl_calls, 2u);
  EXPECT_EQ(sleep_calls, 1u);
  EXPECT_EQ(sleep_ns, 1234567000u);
}

TEST_F(FramebufferWait, LearnedTimerPhaseSelectsAnEarlierTickInsteadOfVblank) {
  quantize_sleep = true;
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  now_ns = 33000000;
  wait.wait(500);
  ASSERT_EQ(now_ns, 40000000u);
  now_ns = 55000000;
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 2u);
  EXPECT_EQ(sleep_calls, 2u);
  EXPECT_EQ(now_ns, 60000000u);
}

TEST_F(FramebufferWait, PhasePredictionRoundsTheFullRequestedTimeout) {
  quantize_sleep = true;
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  now_ns = 33000000;
  wait.wait(500);
  ASSERT_EQ(now_ns, 40000000u);
  now_ns = 55000000;
  wait.wait(6000);
  EXPECT_EQ(ioctl_calls, 3u);
  EXPECT_EQ(sleep_calls, 1u);
  EXPECT_EQ(now_ns, 64000000u);
}

TEST_F(FramebufferWait, InterruptedSleepDoesNotTrainTheTimerPhase) {
  quantize_sleep = true;
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  now_ns = 33000000;
  sleep_failure_errno = EINTR;
  wait.wait(500);
  sleep_failure_errno = 0;
  now_ns = 55000000;
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 3u);
  EXPECT_EQ(sleep_calls, 1u);
  EXPECT_EQ(now_ns, 64000000u);
}

TEST_F(FramebufferWait, ResetDiscardsThePreviousTimerPhase) {
  quantize_sleep = true;
  blit_linux::FramebufferWait wait;
  wait.reset(7);
  now_ns = 33000000;
  wait.wait(500);
  ASSERT_EQ(now_ns, 40000000u);
  wait.reset(8);
  now_ns = 87000000;
  wait.wait(500);
  EXPECT_EQ(ioctl_calls, 5u);
  EXPECT_EQ(sleep_calls, 1u);
  EXPECT_EQ(now_ns, 96000000u);
}
