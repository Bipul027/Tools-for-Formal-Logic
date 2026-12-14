#include "cnf/cnf.h"
#include "count/count.h"
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <linux/perf_event.h>
#include <set>
#include <string>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

#ifdef PROFILE_MODE
static constexpr bool kQuiet = true;
#else
static constexpr bool kQuiet = false;
#endif

using Clock = std::chrono::steady_clock;

struct StageTime
{
    const char *name;
    double sec;
};
static std::vector<StageTime> g_stages;
static Clock::time_point g_last = Clock::now();

static void lap(const char *name)
{
    auto now = Clock::now();
    g_stages.push_back({name, std::chrono::duration<double>(now - g_last).count()});
    g_last = Clock::now();
}

static bool skipped(const char *name)
{
    const char *e = std::getenv("SKIP");
    if (!e)
        return false;
    return (std::string(",") + e + ",").find(std::string(",") + name + ",") != std::string::npos;
}

static void printStages()
{
    double total = 0;
    for (const auto &s : g_stages)
        total += s.sec;
    std::fprintf(stderr, "\n------------- stage timings -------------\n");
    for (const auto &s : g_stages)
        std::fprintf(stderr, "%-26s %11.3f ms  %5.1f%%\n", s.name, s.sec * 1000.0,
                     total > 0 ? 100.0 * s.sec / total : 0.0);
    std::fprintf(stderr, "%-26s %11.3f ms\n", "TOTAL", total * 1000.0);
    std::fprintf(stderr, "-----------------------------------------\n");
}

class HwCacheCounter
{
    int fd_l1_acc = -1;
    int fd_l1_miss = -1;
    int fd_ll_acc = -1;
    int fd_ll_miss = -1;
    int last_err = 0;

    uint64_t l1_acc = 0;
    uint64_t l1_miss = 0;
    uint64_t ll_acc = 0;
    uint64_t ll_miss = 0;

    int openEvent(uint32_t cache_id, uint32_t op_id, uint32_t result_id)
    {
        struct perf_event_attr pe{};
        pe.type = PERF_TYPE_HW_CACHE;
        pe.size = sizeof(struct perf_event_attr);
        pe.config = static_cast<uint64_t>(cache_id) |
                    (static_cast<uint64_t>(op_id) << 8) |
                    (static_cast<uint64_t>(result_id) << 16);
        pe.disabled = 1;
        pe.exclude_kernel = 1;
        pe.exclude_hv = 1;

        int fd = static_cast<int>(syscall(SYS_perf_event_open, &pe, 0, -1, -1, 0));
        if (fd < 0)
            last_err = errno;
        return fd;
    }

    static uint64_t readFd(int fd)
    {
        uint64_t val = 0;
        if (fd >= 0 && read(fd, &val, sizeof(val)) == sizeof(val))
            return val;
        return 0;
    }

    static void printLevel(const char *label, int fd_acc, int fd_miss, uint64_t acc, uint64_t miss)
    {
        if (fd_acc < 0 || fd_miss < 0)
        {
            std::cout << label << ": unavailable\n";
            return;
        }
        uint64_t hits = (acc >= miss) ? (acc - miss) : 0;
        double hit_rate = (acc > 0) ? (100.0 * static_cast<double>(hits) / static_cast<double>(acc)) : 0.0;

        std::cout << label << " -> Reads: " << acc
                  << " | Hits: " << hits
                  << " | Misses: " << miss
                  << " | Hit Rate: " << std::fixed << std::setprecision(2) << hit_rate << "%\n";
    }

public:
    HwCacheCounter()
    {
        fd_l1_acc = openEvent(PERF_COUNT_HW_CACHE_L1D, PERF_COUNT_HW_CACHE_OP_READ, PERF_COUNT_HW_CACHE_RESULT_ACCESS);
        fd_l1_miss = openEvent(PERF_COUNT_HW_CACHE_L1D, PERF_COUNT_HW_CACHE_OP_READ, PERF_COUNT_HW_CACHE_RESULT_MISS);
        fd_ll_acc = openEvent(PERF_COUNT_HW_CACHE_LL, PERF_COUNT_HW_CACHE_OP_READ, PERF_COUNT_HW_CACHE_RESULT_ACCESS);
        fd_ll_miss = openEvent(PERF_COUNT_HW_CACHE_LL, PERF_COUNT_HW_CACHE_OP_READ, PERF_COUNT_HW_CACHE_RESULT_MISS);
    }

    ~HwCacheCounter()
    {
        for (int fd : {fd_l1_acc, fd_l1_miss, fd_ll_acc, fd_ll_miss})
        {
            if (fd >= 0)
                close(fd);
        }
    }

    void start()
    {
        for (int fd : {fd_l1_acc, fd_l1_miss, fd_ll_acc, fd_ll_miss})
        {
            if (fd >= 0)
            {
                ioctl(fd, PERF_EVENT_IOC_RESET, 0);
                ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
            }
        }
    }

    void stop()
    {
        for (int fd : {fd_l1_acc, fd_l1_miss, fd_ll_acc, fd_ll_miss})
        {
            if (fd >= 0)
                ioctl(fd, PERF_EVENT_IOC_DISABLE, 0);
        }
        l1_acc = readFd(fd_l1_acc);
        l1_miss = readFd(fd_l1_miss);
        ll_acc = readFd(fd_ll_acc);
        ll_miss = readFd(fd_ll_miss);
    }

    void print() const
    {
        std::cout << "------------- HARDWARE CACHE ------------\n";
        printLevel("L1D Cache", fd_l1_acc, fd_l1_miss, l1_acc, l1_miss);
        printLevel("LLC Cache", fd_ll_acc, fd_ll_miss, ll_acc, ll_miss);
        if ((fd_l1_acc < 0 || fd_ll_acc < 0) && last_err != 0)
        {
            std::cout << "PMU note: " << std::strerror(last_err);
            if (last_err == EACCES || last_err == EPERM)
                std::cout << " (set kernel.perf_event_paranoid <= 1)";
            std::cout << "\n";
        }
    }
};

static CNF parseDimacsCNF(const std::string &s)
{
    CNF cnf;
    std::set<int> clause;
    size_t i = 0;
    const size_t n = s.size();

    while (i < n)
    {
        while (i < n && (s[i] == ' ' || s[i] == ',' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n'))
            i++;

        if (i >= n)
            break;

        if (s[i] == ';')
        {
            if (!clause.empty())
            {
                cnf.addClause(std::move(clause));
                clause.clear();
            }
            i++;
            continue;
        }

        bool neg = false;
        if (s[i] == '-')
        {
            neg = true;
            i++;
        }
        else if (s[i] == '+')
        {
            i++;
        }

        int var = 0;
        bool hasDigits = false;
        while (i < n && s[i] >= '0' && s[i] <= '9')
        {
            var = var * 10 + (s[i] - '0');
            hasDigits = true;
            i++;
        }

        if (!hasDigits)
        {
            i++;
            continue;
        }

        if (var > 0)
        {
            int lit = neg ? (2 * var + 1) : (2 * var);
            clause.insert(lit);
        }
    }

    if (!clause.empty())
        cnf.addClause(std::move(clause));

    return cnf;
}

int main()
{
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::string s;
    std::getline(std::cin, s);
    lap("read input");

    CNF cnf = parseDimacsCNF(s);
    lap("parseDimacsCNF");

    double elapsed_counting = 0;
    HwCacheCounter hw_cache;

    auto start = Clock::now();
    hw_cache.start();
    Result NumSat = CountCNF(cnf);
    hw_cache.stop();
    auto end = Clock::now();
    elapsed_counting = std::chrono::duration<double>(end - start).count();
    lap("MODEL_COUNTING");

    std::cout << "===============MODEL COUNTING============" << "\n";
    std::cout << ((NumSat.sat) ? "SATISFIABLE" : "UNSAT") << "\n";
    std::cout << "SAT assignments: " << NumSat.satAssignments << "\n";
    std::cout << "Conflicts: " << NumSat.conflicts << "\n";
    std::cout << "Decisions: " << NumSat.decisions << "\n";
    std::cout << "Model Counting Time: " << elapsed_counting << " seconds\n";
    hw_cache.print();

    printStages();
    return 0;
}