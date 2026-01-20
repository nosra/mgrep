#pragma once
#include <string>
#include <tuple>
#include <vector>
#include <cstdint>

// meant to only be in searching / deserializing in dir_scannre
class Indexer {
  public:
    Indexer() = default;
    static void write_idx_file(const std::pair<std::string, std::vector<std::tuple<std::string, int>>>& node,
                    std::ofstream& idx,
                    uint64_t start);
    static uint64_t get_idx(std::string key);
};
