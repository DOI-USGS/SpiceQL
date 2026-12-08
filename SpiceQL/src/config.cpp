#include <SpiceQL/config.h>
#include <SpiceQL/query.h>
#include <SpiceQL/memoized_functions.h>
#include <SpiceQL/inventory.h>

#include <time.h>

#include <algorithm>

#include <fstream>
#include <sstream>
#include <SpiceQL/spiceql_logging.h>

#include <ghc/fs_std.hpp>

using namespace std;
using json = nlohmann::json;

namespace SpiceQL {

  vector<string> frameList() {
    return Inventory::getFrameList();
  }


  namespace {
    // Max depth followed through a chain of deps, matching the recursion limit
    // in resolveConfigDependencies.
    const int MAX_DEP_DEPTH = 10;

    /**
     * TEMPORARY testing toggle. SPICEQL_DEP_KERNEL_ROOTS=0 (or false/off)
     * restores the old evaluateConfig search: a single directory per kernel
     * list, falling back to the whole data area for entries without their own
     * directory. Unset or anything else uses the dep aware roots. Read on every
     * call so it can be flipped at runtime.
     */
    bool depKernelRootsEnabled() {
      const char *val = getenv("SPICEQL_DEP_KERNEL_ROOTS");
      if (!val) return true;
      string s(val);
      std::transform(s.begin(), s.end(), s.begin(), ::tolower);
      return !(s == "0" || s == "false" || s == "off");
    }

    /**
     * Records, for each top-level entry, its deps and the kernel types it
     * defines itself. Must run before resolveConfigDependencies, which merges
     * the deps into the entry and erases the "deps" key, losing which types
     * were inherited and from where.
     */
    json recordDependencies(const json &config) {
      json graph = json::object();
      for (auto it = config.begin(); it != config.end(); ++it) {
        if (!it.value().is_object()) continue;

        json node = {{"deps", json::array()}, {"types", json::array()}};
        for (auto t = it.value().begin(); t != it.value().end(); ++t) {
          if (t.key() == "deps") {
            for (auto &dep : t.value()) {
              if (!dep.is_string()) continue;
              string name = dep.get<string>();
              // deps are json pointers to top-level entries ("/osirisrex")
              if (!name.empty() && name.front() == '/') name.erase(0, 1);
              if (!name.empty()) node["deps"].push_back(name);
            }
          }
          else {
            node["types"].push_back(t.key());
          }
        }
        graph[it.key()] = node;
      }
      return graph;
    }
  }


  Config::Config() {
    string dbPath = getConfigDirectory();
    vector<string> json_paths = glob(dbPath, ".json");

    for(const fs::path &p : json_paths) {
      ifstream i(p);
      json j;
      i >> j;
      for (auto it = j.begin(); it != j.end(); ++it) {
        config[it.key()] = it.value();
      }
    }
    depGraph = recordDependencies(config);
    resolveConfigDependencies(config, config);
  }


  Config::Config(string j) {
    std::ifstream ifs(j);
    config = json::parse(ifs);
    depGraph = recordDependencies(config);
    resolveConfigDependencies(config, config);
  }


  Config::Config(json j, string pointer, json graph) {
    config = j;
    confPointer = pointer;
    // Sub-configs are built from an already resolved config, whose deps are
    // gone, so the graph has to be handed down from the parent.
    depGraph = graph.is_null() ? recordDependencies(config) : graph;
    resolveConfigDependencies(config, config);
  }


  Config Config::operator[](string pointer) {
    if (pointer.at(0) != '/') {
      pointer = "/"+pointer; 
    }

    json::json_pointer p(pointer);
    json::json_pointer pbase(confPointer);
    pointer = (pbase / p).to_string();
    
    Config conf(config, pointer, depGraph);
    return conf;
  }

  Config Config::operator[](vector<string> pointers) {
    json eval_json;

    for (auto &pointer : pointers) {
      json j = config[pointer];
      eval_json[pointer] = j;
    }

    return Config(eval_json, "", depGraph);
  }


  string Config::kernelProvider(const string &entry, const string &kernelType, int depth) const {
    if (depth > MAX_DEP_DEPTH || !depGraph.contains(entry)) {
      return "";
    }
    const json &node = depGraph[entry];
    for (auto &type : node["types"]) {
      if (type == kernelType) {
        return entry;
      }
    }
    for (auto &dep : node["deps"]) {
      string provider = kernelProvider(dep.get<string>(), kernelType, depth + 1);
      if (provider != "") {
        return provider;
      }
    }
    return "";
  }


  string Config::dependencyRoot(const string &dataPath, const string &entry, int depth) const {
    if (depth > MAX_DEP_DEPTH || !depGraph.contains(entry)) {
      return "";
    }
    for (auto &dep : depGraph[entry]["deps"]) {
      string name = dep.get<string>();
      if (fs::exists(dataPath + "/" + name)) {
        return "/" + name;
      }
      string root = dependencyRoot(dataPath, name, depth + 1);
      if (root != "") {
        return root;
      }
    }
    return "";
  }


  vector<string> Config::kernelRoots(const string &dataPath, const string &entry, const string &kernelType) const {
    vector<string> roots;
    auto add = [&roots](const string &root) {
      if (std::find(roots.begin(), roots.end(), root) == roots.end()) {
        roots.push_back(root);
      }
    };

    // A type the entry inherited is searched where the providing entry keeps
    // its kernels, the same place a direct query of the provider would look.
    // Without this, an entry with no directory of its own (ocams, ctx, fc1,
    // ...) searches the whole data area for its inherited types, so generic
    // regexes like pck[0-9]{5}.tpc match other missions' kernels.
    string provider = kernelProvider(entry, kernelType);
    if (provider != "" && provider != entry && fs::exists(dataPath + "/" + provider)) {
      add("/" + provider);
    }

    // An entry with its own directory only ever searches there.
    if (fs::exists(dataPath + "/" + entry)) {
      add("/" + entry);
      return roots;
    }

    // Otherwise try the directory its deps lead to, then the whole data area.
    // The fallback keeps entries whose kernels are spread across missions
    // working, e.g. base.json's moon (deps /base) whose moon_080317.tf only
    // exists under the mission directories.
    string depRoot = dependencyRoot(dataPath, entry);
    if (depRoot != "") {
      add(depRoot);
    }
    add("");
    return roots;
  }

  string Config::getParentPointer(string searchPointer, int pointerPosition) {
    if (pointerPosition < 0) {
      throw exception();
    }

    json::json_pointer pointer(searchPointer);
    json::json_pointer configPointer(confPointer);

    json::json_pointer pathMod;
    vector<string> deconstructedPointer = {""};

    while (pointer != json::json_pointer("")) {
      deconstructedPointer.push_back(pointer.back());
      pointer.pop_back();
    }
    std::reverse(deconstructedPointer.begin(), deconstructedPointer.end());
    if (pointerPosition > deconstructedPointer.size()) {
      throw exception();
    }

    for (int i = 0; i < pointerPosition; i++) {
      pathMod /= deconstructedPointer[i];
    }
    json::json_pointer fullPointer = pathMod;

  // If there is some dependency at the pointer requested, return that instead
    string depPath = getRootDependency(config, fullPointer.to_string());
    if (depPath != "") {
      return depPath;
    }

    return pathMod.to_string();
  }


  json Config::evaluateConfig(string pointerToEval) {
    json::json_pointer pointer(confPointer);
    if (pointerToEval != "") {
      pointer = json::json_pointer(pointerToEval);
    }
    json copyConfig(config);

    json::json_pointer parentPointer;
    string dataPath = getDataDirectory();

    json eval_json(copyConfig);
    if (!eval_json.contains(pointer)) {
      return {};
      // throw invalid_argument(fmt::format("Pointer {} not in config/subset config", pointer.to_string()));
    }
    
    eval_json = eval_json[pointer];

    vector<json::json_pointer> json_to_eval = SpiceQL::findKeyInJson(eval_json, "kernels", true);

    const bool useDepRoots = depKernelRootsEnabled();
    SPDLOG_DEBUG("evaluateConfig using {} kernel search", useDepRoots ? "dep aware" : "legacy");

    for (auto json_pointer:json_to_eval) {
      json::json_pointer full_pointer = pointer / json_pointer;

      // TEMPORARY: legacy search, kept verbatim for A/B testing (see
      // depKernelRootsEnabled). Remove together with the toggle.
      if (!useDepRoots) {
        fs::path fsDataPath(dataPath);
        json::json_pointer kernelPath(getParentPointer(full_pointer.to_string(), 1));
        if (fs::exists(fsDataPath.string() + kernelPath.to_string())) {
          fsDataPath += kernelPath.to_string();
          kernelPath = json::json_pointer("/kernels");
          string kernelType = json::json_pointer(getParentPointer(full_pointer.to_string(), 2)).back();
          kernelPath /= kernelType;
          if (fs::exists(fsDataPath.string() + kernelPath.to_string())) {
            fsDataPath += kernelPath.to_string();
          }
        }
        eval_json[json_pointer] = getPathsFromRegex(fsDataPath.string(), jsonArrayToVector(eval_json[json_pointer]));
        continue;
      }

      json::json_pointer entryPointer(getParentPointer(full_pointer.to_string(), 1));
      json::json_pointer typePointer(getParentPointer(full_pointer.to_string(), 2));
      string entry = entryPointer.empty() ? "" : entryPointer.back();
      string kernelType = typePointer.empty() ? "" : typePointer.back();

      vector<string> roots = entry == "" ? vector<string>{""} : kernelRoots(dataPath, entry, kernelType);
      vector<string> searchPaths;
      for (auto &root : roots) {
        fs::path fsDataPath(dataPath);
        if (root != "") {
          fsDataPath += root;
          json::json_pointer kernelPath("/kernels");
          kernelPath /= kernelType;
          if (fs::exists(fsDataPath.string() + kernelPath.to_string())) {
            fsDataPath += kernelPath.to_string();
          }
        }
        searchPaths.push_back(fsDataPath.string());
      }

      // Each regex takes its matches from the first root that has any. Per
      // regex because deps merge an entry's own regexes with inherited ones,
      // which can live in different places: base.json's moon tspk has its own
      // moon_pa_de421 (under the mission dirs) next to base's de*.bsp.
      vector<vector<string>> res;
      for (auto &regex : jsonArrayToVector(eval_json[json_pointer])) {
        for (auto &searchPath : searchPaths) {
          vector<vector<string>> found = getPathsFromRegex(searchPath, {regex});
          if (!found.empty()) {
            res.push_back(found.front());
            break;
          }
        }
      }
      eval_json[json_pointer] = res;
    }
    copyConfig[pointer] = eval_json;

    return copyConfig;
  }

  unsigned int Config::size() {
    json::json_pointer cpointer(confPointer);
    return config[cpointer].size();
  }


  json Config::getRecursive(string key) {
    vector<string> pointers = findKey(key, true);
    json res;

    for (auto &pointer : pointers) {
      if (pointer.at(0) != '/')
      {
        pointer = "/" + pointer;
      }
      json::json_pointer p(pointer);
      res[p] = get(p.to_string());
    }

    return res;
  }


  json Config::getLatestRecursive(string key) {
    json res = getRecursive(key);
    return getLatestKernels(res);
  }


  json Config::get(string pointer) {
    json res;
    json::json_pointer getConfPointer(confPointer);

    if (pointer != "") {
      if (pointer.at(0) != '/')
      {
        pointer = "/" + pointer;
      }
      json::json_pointer p(pointer);
      json::json_pointer pbase(confPointer);
      getConfPointer = (pbase / p);
    }

    try {
      res = evaluateConfig(getConfPointer.to_string())[getConfPointer];
    }
    catch(const std::invalid_argument& e) {
      throw e;
    }
    return res;
  }


  json Config::getLatest(string pointer) {
    json res;
    res[pointer] = get(pointer);
    return getLatestKernels(res);
  }


  json Config::get(vector<string> pointers) {
    json eval_json;
    json j = {};

    for (auto &pointer : pointers) {
      try {
        j = get(pointer);
        if (pointer != "") {
          if (pointer.at(0) != '/')
          {
            pointer = "/" + pointer;
          }
        }
        json::json_pointer p(pointer);
        eval_json[p] = j;
      }
      catch(const std::exception& e) {
        std::cerr << e.what() << '\n';
      }
    }
    return eval_json;
  }


  json Config::globalConf() {
    json::json_pointer cpointer(confPointer);
    return config[cpointer];
  }


  vector<string> Config::findKey(string key, bool recursive) {
    json::json_pointer cpointer(confPointer);

    vector<string> pointers;
    json subConf = config[cpointer];
    vector<json::json_pointer> ptrs = SpiceQL::findKeyInJson(subConf, key, recursive);
    for(auto &e : ptrs) {
      pointers.push_back(e.to_string());
    }

    return pointers; 
  }

  bool Config::contains(string key) {
    json::json_pointer cpointer(confPointer);

    json subConf = config[cpointer];
    return subConf.contains(key);
  }
}
