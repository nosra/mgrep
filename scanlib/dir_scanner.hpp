#pragma once
#include <filesystem>
#include <map>
#include <vector>
#include <string>
#include <tuple>
#include <nlohmann/json.hpp>

class Dict_scanner {
  public:
    Dict_scanner() = default;
    bool parse_cfg();
    // not const because we modify dict variable
    bool scan_dict(const std::filesystem::path& root);
    bool query_dict(const std::string& pattern);
    bool serialize_dict() const;
    bool deserialize_dict();
    bool search(std::string key) const;

    // indexing funcs
  private:
    // rb tree of tuples of the format (notes.txt, 5)
    std::map<std::string, std::vector<std::tuple<std::string, int>>> dict;
    std::string root;
    nlohmann::json cfg;
};
