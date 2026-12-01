#ifndef CONFIG_H
#define CONFIG_H

#include <cstdint>
#include <string>

class Config {
public:
    std::uint32_t numCpu;
    std::string scheduler;
    std::uint64_t quantumCycles;
    std::uint64_t batchProcessFreq;
    std::uint64_t minIns;
    std::uint64_t maxIns;
    std::uint64_t delaysPerExec;
    std::uint64_t maxOverallMem;
    std::uint64_t memPerFrame;
    std::uint64_t minMemPerProc;
    std::uint64_t maxMemPerProc;

    Config();

    bool loadConfig(const std::string& filename);
};

#endif

