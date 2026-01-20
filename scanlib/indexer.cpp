// helper to dict
#include <string>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <tuple>
#include "indexer.hpp"

using namespace std;

void Indexer::write_idx_file(const pair<string, vector<tuple<string, int>>>& node,
                    ofstream& idx,
                    uint64_t start) {
  // idx should already be opened
  const uint32_t key_len = static_cast<uint32_t>(node.first.size());
  idx.write(reinterpret_cast<const char*>(&key_len), sizeof(key_len));
  idx.write(node.first.data(), key_len);

  // add the location of this within the idx binary
  idx.write(reinterpret_cast<const char*>(&start), sizeof(start));
  
  // idx file structure
  // 3 cat 0
  // 4 file 155
  // etc... etc..
}


// in the future, pragma packing a struct + one big read is way better for reading
// *sigh*
//
uint64_t Indexer::get_idx(string key){
  // open index
  filesystem::path dir_path(DATA_PATH);
  filesystem::path idx_path = dir_path / "index";

  // IMPORTANT: index is sorted by key
  ifstream in(idx_path, ios_base::binary);

  uint32_t key_len;

  // read until we find the key
  while(in.read(reinterpret_cast<char*>(&key_len), sizeof(key_len))){

    // read key into string
    std::string lock;
    lock.resize(key_len);
    in.read(&lock[0], key_len);

    // get the index
    uint64_t lock_idx;
    in.read(reinterpret_cast<char*>(&lock_idx), sizeof(lock_idx));

    // big if
    if(lock == key){
      in.close();
      return static_cast<long>(lock_idx);
    } else if(lock >= key) {
      // because we're sorted, we know this doesn't exist. stop searching
      in.close();
      return -1;
    }
  }
  in.close();
  return -1;
}

