#pragma once

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace blit_checks {
enum class PmuSet : unsigned { Core=0, Cache=2, Branches=4 };
// Diagnostic only. Attach before warmup, count the existing process threads,
// and report raw values with enabled/running times rather than assuming no mux.
// This excludes kernel execution and the separate display-helper process.
class PmuCounters {
  static constexpr unsigned events=6, max_threads=8;
  struct Group {
    int fd[events]={-1,-1,-1,-1,-1,-1};
    unsigned kinds[events]={};
    unsigned count=0;
    bool main=false;
  } groups_[max_threads];
  unsigned count_=0;
  inline static const uint64_t configs_[events]={PERF_COUNT_HW_CPU_CYCLES,PERF_COUNT_HW_INSTRUCTIONS,
    PERF_COUNT_HW_CACHE_REFERENCES,PERF_COUNT_HW_CACHE_MISSES,
    PERF_COUNT_HW_BRANCH_INSTRUCTIONS,PERF_COUNT_HW_BRANCH_MISSES};
  inline static const char *names_[events]={"cycles","instructions","cache_references","cache_misses","branches","branch_misses"};
public:
  PmuCounters()=default;
  PmuCounters(const PmuCounters &)=delete;
  PmuCounters &operator=(const PmuCounters &)=delete;
  ~PmuCounters() {
    for(auto &group:groups_)
      for(int fd:group.fd) if(fd>=0) close(fd);
  }
  bool prepare(PmuSet set=PmuSet::Core) {
    const unsigned first=static_cast<unsigned>(set);
    DIR *tasks=opendir("/proc/self/task");
    if(!tasks) {std::perror("PMU task enumeration");return false;}
    bool good=true;
    while(const auto *entry=readdir(tasks)) {
      char *end=nullptr;
      const long tid=std::strtol(entry->d_name,&end,10);
      if(tid<=0 || *end) continue;
      if(count_==max_threads) {good=false;break;}
      auto &group=groups_[count_];
      group.main=tid==getpid();
      // Small paired groups avoid unschedulable large groups on limited PMUs.
      for(unsigned kind=first;kind<first+2;++kind) {
        perf_event_attr attr{};
        attr.type=PERF_TYPE_HARDWARE;attr.size=sizeof(attr);attr.config=configs_[kind];
        attr.disabled=1;attr.exclude_kernel=1;attr.exclude_hv=1;
        attr.read_format=PERF_FORMAT_GROUP|PERF_FORMAT_TOTAL_TIME_ENABLED|PERF_FORMAT_TOTAL_TIME_RUNNING;
        const int fd=int(syscall(SYS_perf_event_open,&attr,pid_t(tid),-1,group.fd[0],PERF_FLAG_FD_CLOEXEC));
        if(fd<0) {
          std::fprintf(stderr,"sps-pmu: event_unavailable kind=%s errno=%d\n",names_[kind],errno);
          if(kind==first) {good=false;break;}
          continue;
        }
        group.kinds[group.count]=kind;
        group.fd[group.count++]=fd;
      }
      if(!good) break;
      ++count_;
    }
    closedir(tasks);
    std::printf("sps-pmu: prepared=%u threads=%u user_only=1 helper_process_included=0\n",unsigned(good && count_>0),count_);
    return good && count_>0;
  }
  bool begin() {
    for(unsigned i=0;i<count_;++i)
      if(ioctl(groups_[i].fd[0],PERF_EVENT_IOC_RESET,PERF_IOC_FLAG_GROUP) ||
         ioctl(groups_[i].fd[0],PERF_EVENT_IOC_ENABLE,PERF_IOC_FLAG_GROUP)) {
        std::perror("PMU enable");return false;
      }
    return true;
  }
  bool finish() {
    for(unsigned i=0;i<count_;++i)
      if(ioctl(groups_[i].fd[0],PERF_EVENT_IOC_DISABLE,PERF_IOC_FLAG_GROUP)) {
        std::perror("PMU disable");return false;
      }
    for(unsigned i=0;i<count_;++i) {
      const auto &group=groups_[i];
      uint64_t data[3+events]{};
      const auto bytes=read(group.fd[0],data,sizeof(data));
      if(bytes!=ssize_t((3+group.count)*sizeof(uint64_t)) || data[0]!=group.count) {
        std::fprintf(stderr,"sps-pmu: invalid group read thread=%u bytes=%ld\n",i,long(bytes));return false;
      }
      const bool usable=data[1]>0 && data[2]>=data[1]-data[1]/20 && data[3]>0;
      if(!usable) {
        std::printf("sps-pmu: thread=%u main=%u usable=0 enabled_ns=%llu running_ns=%llu reason=insufficient_counter_coverage\n",
          i,unsigned(group.main),static_cast<unsigned long long>(data[1]),static_cast<unsigned long long>(data[2]));
        continue;
      }
      for(unsigned event=0;event<group.count;++event)
        std::printf("sps-pmu: thread=%u main=%u event=%s value=%llu enabled_ns=%llu running_ns=%llu usable=1\n",
          i,unsigned(group.main),names_[group.kinds[event]],static_cast<unsigned long long>(data[3+event]),
          static_cast<unsigned long long>(data[1]),static_cast<unsigned long long>(data[2]));
    }
    return true;
  }
};
}
