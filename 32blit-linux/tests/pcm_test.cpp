#include <gtest/gtest.h>

#include <cerrno>
#include <climits>
#include <cstdarg>
#include <cstring>
#include <memory>
#include <initializer_list>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

extern "C" {
#include <tinyalsa/pcm.h>
#include "pcm_io.h"
}

namespace {
  struct FakeHardware {
    int fd = -1;
    int peer = -1;
    int open_error = 0;
    int refine_error = 0;
    int status_error = 0;
    int close_error = 0;
    int poll_error = 0;
    short poll_events = 0;
    snd_pcm_state_t state = SNDRV_PCM_STATE_RUNNING;
    unsigned int flags = 0;
    unsigned int card = 0;
    unsigned int device = 0;
    int opened = 0;
    int closed = 0;
    int refined = 0;
    int prepared = 0;
    int polled = 0;
    int timeout = -2;
  } hw;

  int fake_open(unsigned int card, unsigned int device, unsigned int flags,
                void **data, snd_node *) {
    hw.card = card;
    hw.device = device;
    hw.flags = flags;
    if (hw.open_error) {
      errno = hw.open_error;
      return -1;
    }
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) < 0)
      return -1;
    hw.fd = sockets[0];
    hw.peer = sockets[1];
    ++hw.opened;
    *data = &hw;
    return hw.fd;
  }

  void fake_close(void *) {
    close(hw.fd);
    close(hw.peer);
    hw.fd = hw.peer = -1;
    ++hw.closed;
    if (hw.close_error)
      errno = hw.close_error;
  }

  bool refine(snd_pcm_hw_params *params) {
    snd_mask formats{};
    for (unsigned int format : {SNDRV_PCM_FORMAT_S16_LE, SNDRV_PCM_FORMAT_U8,
                                SNDRV_PCM_FORMAT_S24_3BE, SNDRV_PCM_FORMAT_MU_LAW,
                                SNDRV_PCM_FORMAT_S20_3LE})
      formats.bits[format / 32] |= 1U << (format % 32);
    auto &mask = params->masks[SNDRV_PCM_HW_PARAM_FORMAT - SNDRV_PCM_HW_PARAM_FIRST_MASK];
    bool any = false;
    for (unsigned int i = 0; i < sizeof(mask.bits) / sizeof(mask.bits[0]); ++i) {
      mask.bits[i] &= formats.bits[i];
      any |= mask.bits[i] != 0;
    }
    if (!any)
      return false;

    struct Limit { unsigned int param, min, max; };
    for (const auto &limit : {Limit{SNDRV_PCM_HW_PARAM_RATE, 8000, 48000},
                              Limit{SNDRV_PCM_HW_PARAM_CHANNELS, 2, 2},
                              Limit{SNDRV_PCM_HW_PARAM_SAMPLE_BITS, 8, 32},
                              Limit{SNDRV_PCM_HW_PARAM_PERIOD_SIZE, 64, 4096},
                              Limit{SNDRV_PCM_HW_PARAM_PERIODS, 2, 8},
                              Limit{SNDRV_PCM_HW_PARAM_BUFFER_SIZE, 512, 32768}}) {
      auto &interval = params->intervals[limit.param - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
      if (interval.min < limit.min)
        interval.min = limit.min;
      if (interval.max > limit.max)
        interval.max = limit.max;
      if (interval.min > interval.max)
        return false;
      interval.integer = 1;
    }
    return true;
  }

  int fake_ioctl(void *, unsigned int command, ...) {
    va_list args;
    va_start(args, command);
    void *arg = va_arg(args, void *);
    va_end(args);
    switch (command) {
    case SNDRV_PCM_IOCTL_HW_REFINE:
      ++hw.refined;
      if (hw.refine_error) {
        errno = hw.refine_error;
        return -1;
      }
      // Intersect, rather than replace, so malformed initial constraints fail.
      if (refine(static_cast<snd_pcm_hw_params *>(arg)))
        return 0;
      errno = EINVAL;
      return -1;
    case SNDRV_PCM_IOCTL_HW_PARAMS:
      if (refine(static_cast<snd_pcm_hw_params *>(arg)))
        return 0;
      errno = EINVAL;
      return -1;
    case SNDRV_PCM_IOCTL_INFO:
      std::memset(arg, 0, sizeof(snd_pcm_info));
      return 0;
    case SNDRV_PCM_IOCTL_SW_PARAMS:
      return 0;
    case SNDRV_PCM_IOCTL_STATUS:
      if (hw.status_error) {
        errno = hw.status_error;
        return -1;
      }
      static_cast<snd_pcm_status *>(arg)->state = hw.state;
      return 0;
    case SNDRV_PCM_IOCTL_PREPARE:
      ++hw.prepared;
      return 0;
    default:
      errno = ENOTTY;
      return -1;
    }
  }

  int fake_poll(void *, pollfd *fds, nfds_t count, int timeout) {
    ++hw.polled;
    hw.timeout = timeout;
    if (hw.poll_error) {
      errno = hw.poll_error;
      return -1;
    }
    if (hw.poll_events) {
      if (count != 1 || !fds) {
        errno = EINVAL;
        return -1;
      }
      fds[0].revents = hw.poll_events;
      return 1;
    }
    return poll(fds, count, timeout);
  }

  using Params = std::unique_ptr<pcm_params, decltype(&pcm_params_free)>;
  using Pcm = std::unique_ptr<pcm, decltype(&pcm_close)>;

  class PcmTest : public testing::Test {
  protected:
    void SetUp() override { hw = FakeHardware{}; }
    void TearDown() override {
      EXPECT_EQ(hw.opened, hw.closed);
      if (hw.fd >= 0)
        fake_close(&hw);
    }

    Pcm open(unsigned int flags = PCM_OUT, pcm_format format = PCM_FORMAT_S16_LE) {
      pcm_config config{};
      config.channels = 2;
      config.rate = 48000;
      config.format = format;
      config.period_size = 256;
      config.period_count = 4;
      return Pcm(pcm_open(0, 0, flags | PCM_NORESTART, &config), pcm_close);
    }
  };

  TEST_F(PcmTest, RefinesCapabilitiesWithoutKeepingDeviceOpen) {
    hw.close_error = EBADF;
    Params params(pcm_params_get(3, 7, PCM_IN), pcm_params_free);
    ASSERT_NE(params, nullptr);
    EXPECT_EQ(hw.card, 3u);
    EXPECT_EQ(hw.device, 7u);
    EXPECT_NE(hw.flags & PCM_IN, 0u);
    EXPECT_NE(hw.flags & PCM_NONBLOCK, 0u);
    EXPECT_EQ(hw.refined, 1);
    EXPECT_EQ(hw.closed, 1);
    EXPECT_EQ(pcm_params_get_min(params.get(), PCM_PARAM_RATE), 8000u);
    EXPECT_EQ(pcm_params_get_max(params.get(), PCM_PARAM_RATE), 48000u);
    EXPECT_EQ(pcm_params_get_min(params.get(), PCM_PARAM_CHANNELS), 2u);
    EXPECT_EQ(pcm_params_get_max(params.get(), PCM_PARAM_CHANNELS), 2u);
    EXPECT_EQ(pcm_params_get_min(params.get(), PCM_PARAM_PERIOD_SIZE), 64u);
    EXPECT_EQ(pcm_params_get_max(params.get(), PCM_PARAM_PERIOD_SIZE), 4096u);
    EXPECT_EQ(pcm_params_get_min(params.get(), PCM_PARAM_PERIODS), 2u);
    EXPECT_EQ(pcm_params_get_max(params.get(), PCM_PARAM_PERIODS), 8u);
    EXPECT_EQ(pcm_params_get_min(params.get(), PCM_PARAM_BUFFER_SIZE), 512u);
    EXPECT_EQ(pcm_params_get_max(params.get(), PCM_PARAM_BUFFER_SIZE), 32768u);
  }

  TEST_F(PcmTest, BusyQueryFailsWithoutRefinementOrCleanupOfUnopenedDevice) {
    hw.open_error = EBUSY;
    Params params(pcm_params_get(0, 0, PCM_OUT), pcm_params_free);
    EXPECT_EQ(params, nullptr);
    EXPECT_EQ(errno, EBUSY);
    EXPECT_NE(hw.flags & PCM_NONBLOCK, 0u);
    EXPECT_EQ(hw.refined, 0);
    EXPECT_EQ(hw.closed, 0);
  }

  TEST_F(PcmTest, RejectedRefinementClosesDeviceAndPreservesFailure) {
    hw.refine_error = EINVAL;
    hw.close_error = EBADF;
    Params params(pcm_params_get(0, 0, PCM_OUT), pcm_params_free);
    EXPECT_EQ(params, nullptr);
    EXPECT_EQ(errno, EINVAL);
    EXPECT_EQ(hw.closed, 1);
  }

  TEST_F(PcmTest, FormatsUseRefinedMaskWithoutAliasingUnknownFormatsToS16) {
    Params params(pcm_params_get(0, 0, PCM_OUT), pcm_params_free);
    ASSERT_NE(params, nullptr);
    EXPECT_EQ(pcm_params_format_test(params.get(), PCM_FORMAT_S16_LE), 1);
    EXPECT_EQ(pcm_params_format_test(params.get(), PCM_FORMAT_U8), 1);
    EXPECT_EQ(pcm_params_format_test(params.get(), PCM_FORMAT_S24_3BE), 1);
    EXPECT_EQ(pcm_params_format_test(params.get(), PCM_FORMAT_S16_BE), 0);
    // These kernel bits are present, but this implementation cannot represent them.
    EXPECT_EQ(pcm_params_format_test(params.get(), PCM_FORMAT_MU_LAW), 0);
    EXPECT_EQ(pcm_params_format_test(params.get(), PCM_FORMAT_S20_3LE), 0);
    EXPECT_EQ(pcm_params_format_test(params.get(), PCM_FORMAT_MAX), 0);
    EXPECT_EQ(pcm_params_format_test(params.get(), static_cast<pcm_format>(-1)), 0);
  }

  TEST_F(PcmTest, InvalidCapabilityArgumentsAreRejected) {
    Params params(pcm_params_get(0, 0, PCM_OUT), pcm_params_free);
    ASSERT_NE(params, nullptr);
    EXPECT_EQ(pcm_params_get_min(params.get(), static_cast<pcm_param>(0)), 0u);
    EXPECT_EQ(errno, EINVAL);
    EXPECT_EQ(pcm_params_get_max(params.get(), static_cast<pcm_param>(UINT_MAX)), 0u);
    EXPECT_EQ(errno, EINVAL);
    EXPECT_EQ(pcm_params_get_min(nullptr, PCM_PARAM_RATE), 0u);
    EXPECT_EQ(errno, EINVAL);
    EXPECT_EQ(pcm_params_get_max(nullptr, PCM_PARAM_RATE), 0u);
    EXPECT_EQ(errno, EINVAL);
    EXPECT_EQ(pcm_params_format_test(nullptr, PCM_FORMAT_S16_LE), 0);
    pcm_params_free(nullptr);
  }

  TEST_F(PcmTest, UnsupportedConfigurationDoesNotBecomeS16) {
    auto stream = open(PCM_OUT, PCM_FORMAT_MU_LAW);
    EXPECT_FALSE(pcm_is_ready(stream.get()));
    EXPECT_EQ(errno, EINVAL);
  }

  TEST_F(PcmTest, PackedFormatSurvivesConfiguration) {
    auto stream = open(PCM_OUT, PCM_FORMAT_S24_3BE);
    ASSERT_TRUE(pcm_is_ready(stream.get()));
    EXPECT_EQ(pcm_get_format(stream.get()), PCM_FORMAT_S24_3BE);
  }

  TEST_F(PcmTest, PlaybackWaitObservesWritableDescriptorAndTimeout) {
    auto stream = open();
    ASSERT_TRUE(pcm_is_ready(stream.get()));
    EXPECT_EQ(pcm_wait(stream.get(), 25), 1);
    EXPECT_EQ(hw.timeout, 25);
    char buffer[4096]{};
    while (send(hw.fd, buffer, sizeof(buffer), MSG_DONTWAIT | MSG_NOSIGNAL) > 0) {}
    ASSERT_EQ(errno, EAGAIN);
    EXPECT_EQ(pcm_wait(stream.get(), 0), 0);
    EXPECT_EQ(hw.timeout, 0);
  }

  TEST_F(PcmTest, CaptureWaitRequiresReadableData) {
    auto stream = open(PCM_IN);
    ASSERT_TRUE(pcm_is_ready(stream.get()));
    EXPECT_EQ(pcm_wait(stream.get(), 0), 0);
    ASSERT_EQ(write(hw.peer, "x", 1), 1);
    EXPECT_EQ(pcm_wait(stream.get(), 25), 1);
    EXPECT_EQ(hw.timeout, 25);
  }

  TEST_F(PcmTest, InterruptedPollPreservesErrnoWithoutRetrying) {
    auto stream = open();
    ASSERT_TRUE(pcm_is_ready(stream.get()));
    hw.poll_error = EINTR;
    EXPECT_EQ(pcm_wait(stream.get(), 17), -1);
    EXPECT_EQ(errno, EINTR);
    EXPECT_EQ(hw.polled, 1);
    EXPECT_EQ(hw.timeout, 17);
  }

  TEST_F(PcmTest, PollFailuresDoNotPrepareOrRestartStream) {
    auto stream = open();
    ASSERT_TRUE(pcm_is_ready(stream.get()));
    struct Failure { short events; snd_pcm_state_t state; int error; };
    for (const auto &failure : {
           Failure{POLLERR, SNDRV_PCM_STATE_XRUN, EPIPE},
           Failure{POLLERR, SNDRV_PCM_STATE_SUSPENDED, ESTRPIPE},
           Failure{POLLERR, SNDRV_PCM_STATE_DISCONNECTED, ENODEV},
           Failure{POLLERR, SNDRV_PCM_STATE_RUNNING, EIO},
           Failure{POLLHUP, SNDRV_PCM_STATE_RUNNING, ENODEV},
           Failure{POLLNVAL, SNDRV_PCM_STATE_RUNNING, EBADF},
           Failure{static_cast<short>(POLLERR | POLLOUT), SNDRV_PCM_STATE_XRUN, EPIPE}}) {
      hw.poll_events = failure.events;
      hw.state = failure.state;
      EXPECT_EQ(pcm_wait(stream.get(), 0), -1);
      EXPECT_EQ(errno, failure.error);
    }
    EXPECT_EQ(hw.prepared, 0);
  }

  TEST_F(PcmTest, StatusFailurePreservesErrno) {
    auto stream = open();
    ASSERT_TRUE(pcm_is_ready(stream.get()));
    hw.poll_events = POLLERR;
    hw.status_error = ENODEV;
    EXPECT_EQ(pcm_wait(stream.get(), 0), -1);
    EXPECT_EQ(errno, ENODEV);
  }

  TEST_F(PcmTest, InvalidStreamsFailWithoutPolling) {
    EXPECT_EQ(pcm_wait(nullptr, 0), -1);
    EXPECT_EQ(errno, EBADF);
    hw.open_error = ENODEV;
    auto stream = open();
    EXPECT_EQ(pcm_wait(stream.get(), 0), -1);
    EXPECT_EQ(errno, EBADF);
    EXPECT_EQ(hw.polled, 0);
  }
}

extern "C" {
  const pcm_ops hw_ops = {
    fake_open, fake_close, fake_ioctl, nullptr, nullptr, fake_poll
  };
}
