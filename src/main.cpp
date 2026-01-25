#include "dir_scanner.hpp"
#include <vector>
#include <string>
#include <thread>
#include <chrono>
#include <iostream>
#include <algorithm>
#include <unordered_set>
#include <filesystem>
#include <fstream>

// imgrep index <dir>: scan .txt files, store word -> list of (file, line)
// imgrep query <word>: print occurences
#include <nlohmann/json.hpp>
using json = nlohmann::json;

#define USAGE "Usage: imgrep [index|query] [path|term]"

using steady_clock_t = std::chrono::steady_clock;

// estimating the number of files within a directory; batch_size is calibrated based on this.
size_t estimate_file_count(const std::filesystem::path& root, const std::unordered_set<std::string>& stop_dirs) {
    size_t count = 0;
    try {
        for (auto it = std::filesystem::recursive_directory_iterator(root);
             it != std::filesystem::recursive_directory_iterator();
             ++it) {
             
             const std::string name = it->path().filename().string();
             
             // check if we should ignore this directory
             // if we find a stop dir, we stop descending into it immediately.
             if (it->is_directory() && stop_dirs.contains(name)) {
                 it.disable_recursion_pending();
                 continue;
             }

             // 2. Only count regular files
             if(it->is_regular_file()) {
                 count++;
             }
        }
    } catch (...) {
        return 0;
    }
    return count;
}

int main(int argc, char* argv[]){
  
  if(argc < 3){
    std::cout << USAGE << std::endl;
    return -1;
  }
  // TODO: implement usage for user
  // TODO: secondary index for deserializing the binary
  // grab args
  std::vector<std::string> args(argv, argv + argc);
  std::string method = args[1];
  std::string choice = args[2];

  // retrieving ignored directories
  std::unordered_set<std::string> stop_dirs;
  try {
      std::filesystem::path cfg_path(CONFIG_PATH);
      std::ifstream cfg_file(cfg_path);
      json cfg = json::parse(cfg_file);
      stop_dirs = cfg.at("ignored_directories").get<std::unordered_set<std::string>>();
  } catch (const std::exception& e) {
      std::cerr << "[!] could not load config for estimation: " << e.what() << std::endl;
      // proceed with empty stop_dirs if config fails
  }

  // define a scanner
  Dict_scanner scanner;
  scanner.parse_cfg();

  if(method == "index"){
    auto start = steady_clock_t::now();

    const unsigned nthreads = std::thread::hardware_concurrency();
    size_t total_files = estimate_file_count(choice, stop_dirs);

    // spliting work so each thread visits the queue around 4 times
    std::cout << "[+] estimating file size..." << std::endl;
    size_t batch_size = total_files / (nthreads * 4);
    batch_size = std::clamp(batch_size, (size_t)100, (size_t)5000);

    // if directory is tiny, force batch_size to 1 to try and use threads
    if(total_files < 1000) 
      batch_size = std::max((size_t)1, total_files / nthreads);

    std::cout << "[+] files: " << total_files << " | threads: " << nthreads 
         << " | optimal batch size: " << batch_size << std::endl;

    std::vector<std::thread> threads;
    // spawn worker threads
    for(int i = 0; i < nthreads; ++i){
      threads.emplace_back(&Dict_scanner::worker_batch, &scanner, batch_size);
    }
    scanner.scan_dict_batch(choice, batch_size);

    // wait for threads to finish
    for(auto& t : threads){
      t.join();
    }

    // serialize it
    scanner.serialize_dict();

    // benchmarking
    auto end = steady_clock_t::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);

    std::cout << "[+] elapsed: " << elapsed.count() << " ms\n";

  } else if(method == "query"){
    // no need to reconstruct the binary tree now
    scanner.search(choice);

    // scanner.deserialize_dict();
    // scanner.query_dict(choice);
  } else {
    // usage() would go here
    std::cout << USAGE << std::endl;
  }

  return 0;
}
