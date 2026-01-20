#include <filesystem>
#include <map>
#include <string>
#include <sstream>
#include <fstream>
#include <iostream>
#include <cstdint> // to ensure serialized binaries are equivalent on different archs
#include <unordered_set>

// package manager stuff
#include <nlohmann/json.hpp>
using json = nlohmann::json;

// header files
#include "dir_scanner.hpp"
#include "indexer.hpp"

// TODO: add a template as a "macro" for reinterpret_cast<char*>(ptr)
// TODO: consider turning this into a service: https://learn.microsoft.com/en-us/windows/win32/api/winsvc/nf-winsvc-startservicectrldispatchera?redirectedfrom=MSDN
// TODO: make a config file for this whole shibang

using namespace std;

// filtering out extremely common words that would never be searched for
// TODO: add a flag to disable this
bool Dict_scanner::parse_cfg(){
  // create cfg json obj
  filesystem::path cfg_path(CONFIG_PATH);
  ifstream cfg(cfg_path);
  this->cfg = json::parse(cfg);

  return true;
}

bool Dict_scanner::scan_dict(const filesystem::path& root){
  // guard cases
  if(!filesystem::exists(root))
    return false;

  //get the blacklistsed stuff within our json object
  // NOTE: this assumes parse_cfg has already RAN!
  const auto STOP_WORDS =
    this->cfg.at("ignored_words").get<std::unordered_set<std::string>>();

  const auto STOP_DIRS =
    this->cfg.at("ignored_directories").get<std::unordered_set<std::string>>();

  // scan through each file
  for(auto it = filesystem::recursive_directory_iterator(root);
      it != filesystem::recursive_directory_iterator();
      ++it){
    auto& entry = *it;
    const std::string name = entry.path().filename().string();

    if(STOP_DIRS.find(name) != STOP_DIRS.end()){
      // cout << "skipping directory" << endl;
      it.disable_recursion_pending();
    }
    
    if(!entry.is_regular_file())
      continue;

    // open file
    const auto& cur_path = entry.path();
    ifstream in(cur_path);

    // while loop vars
    string line;
    int line_cnt = 0;

    // path difference
    filesystem::path diff = cur_path.lexically_relative(root);

    // step through file
    while(getline(in, line)){
      ++line_cnt;

      // pre process line
      // iterate through the line by reference (&c) to modify it in place
      for(char &c : line) {
        if(isalpha(static_cast<unsigned char>(c))) {
            // it's a letter: keep it, but make sure it's lowercase
            c = tolower(c);
        } else {
            // it's not a letter (number, punctuation, bracket); turn into space
            c = ' ';
        }
      }

      // open a new string stream on the current line
      istringstream iss(line);
      string word;
      
      // from geekforgeeks
      while(iss >> word) {
        
        // filter too short words
        // TODO: again, make some options for enabling / disabling these
        if(word.length() < 3) 
          continue;

        if(isdigit(word[0]))
          continue;

        // is it part of our blacklist?
        if(STOP_WORDS.find(word) != STOP_WORDS.end())
          continue;

        //#ifndef NDEBUG
        //cout << "[+] scanning:" << word << endl;
        //#endif

        // add it to the tree
        this->dict[word].emplace_back(diff.string(), line_cnt);
      }
    }
  }
  // store root
  // cout << root.string() << endl;
  Dict_scanner::root = root.string();
  return true;
}

// olog(n)
bool Dict_scanner::query_dict(const string& pattern){
  auto it = this->dict.find(pattern);
  if(it == this->dict.end()){
    cout << "Key: " << pattern << " not found!\n";
    return false;
  }
  // the node exists; iterate through it
  for(const auto& entry : it->second)
    cout << get<0>(entry) << ":" << get<1>(entry) << "\n";

  return true;
}

bool Dict_scanner::serialize_dict() const {
  // get path from CMAKE
  filesystem::path dir_path(DATA_PATH);
  
  // tree binary
  filesystem::path full_path = dir_path / "tree";

  // index binary
  filesystem::path idx_path = dir_path / "index";

  // open
  ofstream out(full_path, ios_base::binary);
  ofstream idx(idx_path, ios_base::binary);

  // start by writing the root directory
  const uint32_t root_len = static_cast<uint32_t>(this->root.size());
  out.write(reinterpret_cast<const char*>(&root_len), sizeof(root_len));
  out.write(this->root.data(), root_len);

  // length / data encoding
  for(const auto& node : this->dict){

    // pass node to indexer
    // TODO: flag for this in the CLI
    Indexer::write_idx_file(node, idx, static_cast<uint64_t>(out.tellp()));

    // get key string length, # vecs
    const uint32_t key_len = static_cast<uint32_t>(node.first.size());
    const uint32_t vec_len = static_cast<uint32_t>(node.second.size());

    // hard part: serializing the vector<tuple<string, int>>
    // in our binary, it should like like this (with no spaces, obv):
    //
    //     # of tuples @ key   int value @ tuple (line #)
    //       v                    v
    // 3 cat 3 15 ../src/main.cpp 22  26 ../scanlib/dir_scanner.cpp 15 26 ../scanlib/dir_scanner.hpp 2 [next node]
    // ^        ^
    //key len   |
    //        tuple's string size

    // start by writing the key to our binary
    out.write(reinterpret_cast<const char*>(&key_len), sizeof(key_len));
    out.write(node.first.data(), key_len);

    // cout << node.first << endl;

    // write the # of vecs
    out.write(reinterpret_cast<const char*>(&vec_len), sizeof(uint32_t));

    // now write the vector<tuple<string, int>>
    for(const auto& entry : node.second){
      const string& pattern = get<0>(entry);
      const int& line = get<1>(entry);

      // write the tuple string
      const uint32_t pattern_len = static_cast<uint32_t>(pattern.size());
      out.write(reinterpret_cast<const char*>(&pattern_len), sizeof(uint32_t));
      out.write(pattern.data(), pattern_len);

      // write the line location
      out.write(reinterpret_cast<const char*>(&line), sizeof(line));
    }
  }
  out.close();
  idx.close();
  return true;
}

bool Dict_scanner::deserialize_dict() {
  // open up a file for reading
  filesystem::path dir_path(DATA_PATH);
  filesystem::path full_path = dir_path / "tree";

  ifstream in(full_path, ios_base::binary);

  // buffer for 4 bytes
  uint32_t key_len;

  // read till eof
  while(in.read(reinterpret_cast<char*>(&key_len), sizeof(key_len))){
    // read len bytes after key int
    std::string key;
    key.resize(key_len);
    in.read(&key[0], key_len);

    // read # tuples at this key
    uint32_t num_tuples;
    in.read(reinterpret_cast<char*>(&num_tuples), sizeof(num_tuples));

    for(uint32_t i = 0; i < num_tuples; i++){
      // read the length of the string here
      uint32_t tup_string_size;
      in.read(reinterpret_cast<char*>(&tup_string_size), sizeof(tup_string_size));

      // read the string here
      std::string tup_string_data;
      tup_string_data.resize(tup_string_size);
      in.read(&tup_string_data[0], tup_string_size);

      // read the line location
      uint32_t tup_line;
      in.read(reinterpret_cast<char*>(&tup_line), sizeof(tup_line));

      // finally, add it to the dictionary
      this->dict[key].emplace_back(tup_string_data, tup_line);
    }
  }
  return true;
}
 
bool Dict_scanner::search(string key) const{
  // open file for reading
  filesystem::path dir_path(DATA_PATH);
  filesystem::path full_path = dir_path / "tree";

  ifstream in(full_path, ios_base::binary);

  // grab root directory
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
  // cout << "Found: " << key << " at index " 
  //    << index << " in index binary!" << endl;

  // money shot
  in.seekg(index);

  uint32_t key_len;
  in.read(reinterpret_cast<char*>(&key_len), sizeof(key_len));

  // move to start of vec arr
  in.seekg(key_len, ios::cur);

  // write everything out to the buffer
  uint32_t num_tuples;
  in.read(reinterpret_cast<char*>(&num_tuples), sizeof(num_tuples));

  string output_buffer;

  for(uint32_t i = 0; i < num_tuples; i++){
    // read the length of the string here
    uint32_t tup_string_size;
    in.read(reinterpret_cast<char*>(&tup_string_size), sizeof(tup_string_size));

    // read the string here
    std::string tup_string_data;
    tup_string_data.resize(tup_string_size);
    in.read(&tup_string_data[0], tup_string_size);

    // read the line location
    uint32_t tup_line;
    in.read(reinterpret_cast<char*>(&tup_line), sizeof(tup_line));

    // finally, add this to our buffer
    output_buffer += root;
    output_buffer += '\\';
    output_buffer += tup_string_data;
    output_buffer += ':';
    output_buffer += std::to_string(tup_line);
    output_buffer += '\n';
  }
  // print all at once
  cout << output_buffer;
  in.close();
  return true;
}


