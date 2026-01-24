#pragma once
#include <filesystem>
#include <map>
#include <vector>
#include <string>
#include <tuple>
#include <nlohmann/json.hpp>
#include <mutex>


// self contained chunk of work from a SINGLE thread**
struct ThreadPartition {
  // storing paths strings once here, so we can index them
  std::vector<std::string> paths;

  // storing the index into the paths vector
  // this will have the index representing the location of the path within 'paths', and the line location
  std::unordered_map<std::string, std::vector<std::pair<uint32_t, int>>> map;
};

class Dict_scanner {
  public:
    Dict_scanner() = default;
    bool parse_cfg();
    void worker_batch(size_t batch_size); 
    bool scan_dict_batch(const std::filesystem::path& root, size_t batch_size);
    bool query_dict(const std::string& pattern);
    bool serialize_dict() const;
    bool deserialize_dict();
    bool search(std::string key) const;

  private:
    // storing the 
    std::vector<ThreadPartition> partitions;
    std::mutex partitions_mutex;

    std::string root;
    nlohmann::json cfg;
};
