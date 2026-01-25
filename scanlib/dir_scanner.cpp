#include <filesystem>
#include <map>
#include <string>
#include <sstream>
#include <fstream>
#include <iostream>
#include <cstdint> // to ensure serialized binaries are equivalent on different archs
#include <unordered_set>
#include <thread>
#include <queue>
#include <mutex>

// package manager stuff
#include <nlohmann/json.hpp>
using json = nlohmann::json;

// header files
#include "dir_scanner.hpp"
#include "indexer.hpp"

// TODO: add a template as a "macro" for reinterpret_cast<char*>(ptr)
// TODO: consider turning this into a service: https://learn.microsoft.com/en-us/windows/win32/api/winsvc/nf-winsvc-startservicectrldispatchera?redirectedfrom=MSDN
// DONE: make a config file for this whole shibang

using namespace std;

queue<filesystem::path> work;
mutex work_mutex;
condition_variable cv;
bool done = false;

// helper funcs
void preprocess_line(string& line) {
  for(char &c : line) {
    if(isalpha(static_cast<unsigned char>(c))) {
        c = tolower(c);
    } else {
        c = ' ';
    }
  }
}

// class impl
bool Dict_scanner::parse_cfg(){
  filesystem::path cfg_path(CONFIG_PATH);
  ifstream cfg(cfg_path);
  this->cfg = json::parse(cfg);
  return true;
}

void Dict_scanner::worker_batch(size_t batch_size) {
    ThreadPartition local_part;

    // pre allocating storage for the paths.
    local_part.paths.reserve(100);

    string line; 
    string word;
    word.reserve(32); 

    while (true) {
        vector<filesystem::path> batch;
        {
            unique_lock lock(work_mutex);
            cv.wait(lock, [&] { return done || !work.empty(); });

            if (done && work.empty()) break;

            for (size_t i = 0; i < batch_size && !work.empty(); ++i) {
                batch.push_back(std::move(work.front()));
                work.pop();
            }
        }

        if (batch.empty()) continue;

        for (auto& path : batch) {
            ifstream in(path);
            if (!in) continue;

            const auto STOP_WORDS = this->cfg.at("ignored_words").get<unordered_set<string>>();
            int line_cnt = 0;
            
            // interning the filename
            // storing the string once, getting the integer index
            uint32_t file_idx = static_cast<uint32_t>(local_part.paths.size());
            local_part.paths.push_back(path.lexically_relative(root).string());

            while (getline(in, line)) {
                ++line_cnt;
                // manual parsing loop
                for (char c : line) {
                    if (isalpha(static_cast<unsigned char>(c))) {
                        word += tolower(c);
                    } else {
                        if (!word.empty()) {
                            if (word.length() >= 3 && !isdigit(word[0]) && !STOP_WORDS.contains(word)) {
                                // storing the index instead of a string, and the line count
                                local_part.map[word].emplace_back(file_idx, line_cnt);
                            }
                            word.clear();
                        }
                    }
                }
                // catch last word
                if (!word.empty()) {
                    if (word.length() >= 3 && !isdigit(word[0]) && !STOP_WORDS.contains(word)) {
                        local_part.map[word].emplace_back(file_idx, line_cnt);
                    }
                    word.clear();
                }
            }
        }
    } 

    // dump all work at once into our shared dict
    if (!local_part.map.empty()) {
        lock_guard lock(partitions_mutex);
        partitions.push_back(std::move(local_part));
    }
}

// threading this dictionary scanner
bool Dict_scanner::scan_dict_batch(const filesystem::path& root, size_t batch_size) {
    if (!filesystem::exists(root)) return false;

    // first getting the root string
    Dict_scanner::root = root.string();
    const auto STOP_DIRS = this->cfg.at("ignored_directories").get<unordered_set<string>>();

    // allocating the current batch paths
    vector<filesystem::path> current_batch;

    for (auto it = filesystem::recursive_directory_iterator(root);
         it != filesystem::recursive_directory_iterator();
         ++it) {

        auto& entry = *it;
        const string name = entry.path().filename().string();

        // guard cases
        if (STOP_DIRS.contains(name))
            it.disable_recursion_pending();

        if (!entry.is_regular_file())
            continue;

        /// adding this entry to the current batch
        current_batch.push_back(entry.path());

        // pass it to the work queue
        if (current_batch.size() >= batch_size) {
            {
                lock_guard<mutex> lock(work_mutex);
                for (auto& f : current_batch) work.push(f);
            }
            cv.notify_all();
            current_batch.clear();
        }
    }

    // if at the conclusion of our recursive loop, we're not done with the batch, offload the extra work to a different thread
    if (!current_batch.empty()) {
        {
            lock_guard<mutex> lock(work_mutex);
            for (auto& f : current_batch) work.push(f);
        }
        cv.notify_all();
    }

    {
        lock_guard<mutex> lock(work_mutex);
        done = true;
    }
    cv.notify_all();

    return true;
}

// updated serialization to RESOLVE indices back to strings
bool Dict_scanner::serialize_dict() const {
    filesystem::path dir_path(DATA_PATH);
    ofstream out(dir_path / "tree", ios_base::binary);
    ofstream idx(dir_path / "index", ios_base::binary);

    // start by writing out the root directory
    const uint32_t root_len = static_cast<uint32_t>(this->root.size());
    out.write(reinterpret_cast<const char*>(&root_len), sizeof(root_len));
    out.write(this->root.data(), root_len);

    // collecting all unique keys
    vector<string> all_keys;
    size_t total_size = 0;
    for(const auto& part : partitions) 
        total_size += part.map.size();
    
    all_keys.reserve(total_size);

    for (const auto& part : partitions) {
        for (const auto& pair : part.map) {
            all_keys.push_back(pair.first);
        }
    }

    // sorting keys
    sort(all_keys.begin(), all_keys.end());
    auto last = unique(all_keys.begin(), all_keys.end());
    all_keys.erase(last, all_keys.end());

    // write data
    for (const auto& key : all_keys) {
        vector<tuple<string, int>> combined_vec;
        
        // resolve indices from all partitions
        for (const auto& part : partitions) {
            auto it = part.map.find(key);
            if (it != part.map.end()) {
                // translating the internal index to the actual string path
                for(const auto& entry : it->second) {
                    uint32_t path_idx = entry.first;
                    int line = entry.second;
                    // look up the string in the partition's path list
                    combined_vec.emplace_back(part.paths[path_idx], line);
                }
            }
        }

        // write it to stdout
        pair<string, vector<tuple<string, int>>> node = {key, combined_vec}; 
        Indexer::write_idx_file(node, idx, static_cast<uint64_t>(out.tellp()));

        const uint32_t key_len = static_cast<uint32_t>(key.size());
        const uint32_t vec_len = static_cast<uint32_t>(combined_vec.size());

        out.write(reinterpret_cast<const char*>(&key_len), sizeof(key_len));
        out.write(key.data(), key_len);
        out.write(reinterpret_cast<const char*>(&vec_len), sizeof(uint32_t));

        for (const auto& entry : combined_vec) {
            const string& pattern = get<0>(entry);
            const int& line = get<1>(entry);
            const uint32_t pattern_len = static_cast<uint32_t>(pattern.size());
            
            out.write(reinterpret_cast<const char*>(&pattern_len), sizeof(uint32_t));
            out.write(pattern.data(), pattern_len);
            out.write(reinterpret_cast<const char*>(&line), sizeof(line));
        }
    }

    out.close();
    idx.close();
    return true;
}

bool Dict_scanner::deserialize_dict() {
  filesystem::path dir_path(DATA_PATH);
  filesystem::path full_path = dir_path / "tree";
  ifstream in(full_path, ios_base::binary);
  if (!in) return false;

  ThreadPartition loaded_part;
  
  uint32_t root_len;
  in.read(reinterpret_cast<char*>(&root_len), sizeof(root_len));
  in.seekg(root_len, ios::cur);

  uint32_t key_len;
  while(in.read(reinterpret_cast<char*>(&key_len), sizeof(key_len))){
    std::string key;
    key.resize(key_len);
    in.read(&key[0], key_len);

    uint32_t num_tuples;
    in.read(reinterpret_cast<char*>(&num_tuples), sizeof(num_tuples));

    for(uint32_t i = 0; i < num_tuples; i++){
      uint32_t tup_string_size;
      in.read(reinterpret_cast<char*>(&tup_string_size), sizeof(tup_string_size));

      std::string tup_string_data;
      tup_string_data.resize(tup_string_size);
      in.read(&tup_string_data[0], tup_string_size);

      uint32_t tup_line;
      in.read(reinterpret_cast<char*>(&tup_line), sizeof(tup_line));

      // for simplicity in single-threaded deserialize, 
      // we treat every unique string as a new "path"
      uint32_t idx = static_cast<uint32_t>(loaded_part.paths.size());
      loaded_part.paths.push_back(tup_string_data);
      loaded_part.map[key].emplace_back(idx, tup_line);
    }
  }
  
  this->partitions.clear();
  this->partitions.push_back(std::move(loaded_part));
  return true;
}

bool Dict_scanner::query_dict(const string& pattern) {
    bool found = false;
    for (const auto& part : partitions) {
        auto it = part.map.find(pattern);
        if (it != part.map.end()) {
            found = true;
            for (const auto& entry : it->second) {
                // money shot -- we resolve the index to string its path string
                cout << part.paths[entry.first] << ":" << entry.second << "\n";
            }
        }
    }
    if (!found) cout << "Key: " << pattern << " not found!\n";
    return found;
}

bool Dict_scanner::search(string key) const{
  // no changes
  filesystem::path dir_path(DATA_PATH);
  filesystem::path full_path = dir_path / "tree";
  ifstream in(full_path, ios_base::binary);

  uint32_t root_len;
  string root;
  in.read(reinterpret_cast<char*>(&root_len), sizeof(root_len));
  root.resize(root_len);
  in.read(&root[0], root_len);

  uint64_t index = Indexer::get_idx(key);
  if(index == -1){
    cout << key << " not within directory" << endl;
    return false;
  }

  // money shot
  in.seekg(index);

  uint32_t key_len;
  in.read(reinterpret_cast<char*>(&key_len), sizeof(key_len));
  in.seekg(key_len, ios::cur);

  uint32_t num_tuples;
  in.read(reinterpret_cast<char*>(&num_tuples), sizeof(num_tuples));

  string output_buffer;

  for(uint32_t i = 0; i < num_tuples; i++){
    uint32_t tup_string_size;
    in.read(reinterpret_cast<char*>(&tup_string_size), sizeof(tup_string_size));

    std::string tup_string_data;
    tup_string_data.resize(tup_string_size);
    in.read(&tup_string_data[0], tup_string_size);

    uint32_t tup_line;
    in.read(reinterpret_cast<char*>(&tup_line), sizeof(tup_line));

    // fixing the double backslash
    // windows seems to handle concatenation weird
    filesystem::path p = filesystem::path(root) / tup_string_data;

    output_buffer += p.string();
    output_buffer += ':';
    output_buffer += to_string(tup_line);
    output_buffer += '\n';
  }
  cout << output_buffer;
  in.close();
  return true;
}
