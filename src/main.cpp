#include "dir_scanner.hpp"
#include <vector>
#include <string>

// imgrep index <dir>: scan .txt files, store word -> list of (file, line)
// imgrep query <word>: print occurences
int main(int argc, char* argv[]){
  if(argc < 3){
    return -1;
  }
  // TODO: implement usage for user
  // TODO: secondary index for deserializing the binary
  // grab args
  std::vector<std::string> args(argv, argv + argc);
  std::string method = args[1];
  std::string choice = args[2];

  // define a scanner
  Dict_scanner scanner;
  scanner.parse_cfg();

  if(method == "index"){
    scanner.scan_dict(choice);
    scanner.serialize_dict();
  } else if(method == "query"){
    // no need to reconstruct the binary tree now
    scanner.search(choice);

    // scanner.deserialize_dict();
    // scanner.query_dict(choice);
  } else {
    // usage() would go here
  }

  return 0;
}
