#include <fstream>
#include <algorithm>

#include <gtest/gtest.h>

#include <ghc/fs_std.hpp>

#include "Fixtures.h"

#include <SpiceQL/config.h>
#include <SpiceQL/utils.h>
#include <SpiceQL/query.h>
#include <SpiceQL/memo.h>
#include <SpiceQL/inventory.h>

using namespace std;
using json = nlohmann::json;
using namespace SpiceQL;


TEST_F(IsisDataDirectory, FunctionalTestConfigEval) {
  Config testConfig;
  json config_eval_res = testConfig.get();
  json pointer_eval_res = testConfig.get("/clementine1");

  json::json_pointer pointer = "/ck/reconstructed/kernels"_json_pointer;
  int expected_number = 0;
  EXPECT_EQ(SpiceQL::getKernelsAsVector(config_eval_res["clementine1"][pointer]).size(), expected_number);
  EXPECT_EQ(SpiceQL::getKernelsAsVector(pointer_eval_res[pointer]).size(), expected_number);
  EXPECT_EQ(testConfig["clementine1"][pointer.to_string()].size(), 1);

  pointer = "/ck/smithed/kernels"_json_pointer;
  expected_number = 1;
  EXPECT_EQ(SpiceQL::getKernelsAsVector(config_eval_res["clementine1"][pointer]).size(), expected_number);
  EXPECT_EQ(SpiceQL::getKernelsAsVector(pointer_eval_res[pointer]).size(), expected_number);
  EXPECT_EQ(testConfig["clementine1"][pointer.to_string()].size(), expected_number);

  pointer = "/spk/reconstructed/kernels"_json_pointer;
  expected_number = 0;
  EXPECT_EQ(SpiceQL::getKernelsAsVector(config_eval_res["clementine1"][pointer]).size(), expected_number);
  EXPECT_EQ(SpiceQL::getKernelsAsVector(pointer_eval_res[pointer]).size(), expected_number);
  EXPECT_EQ(testConfig["clementine1"][pointer.to_string()].size(), 1);

  pointer = "/fk/kernels"_json_pointer;
  expected_number = 3;
  EXPECT_EQ(SpiceQL::getKernelsAsVector(config_eval_res["clementine1"][pointer]).size(), expected_number);
  EXPECT_EQ(SpiceQL::getKernelsAsVector(pointer_eval_res[pointer]).size(), expected_number);
  EXPECT_EQ(testConfig["clementine1"][pointer.to_string()].size(), 1);

  pointer = "/sclk/kernels"_json_pointer;
  expected_number = 1;
  EXPECT_EQ(SpiceQL::getKernelsAsVector(config_eval_res["clementine1"][pointer]).size(), expected_number);
  EXPECT_EQ(SpiceQL::getKernelsAsVector(pointer_eval_res[pointer]).size(), expected_number);
  EXPECT_EQ(testConfig["clementine1"][pointer.to_string()].size(), 1);

  pointer = "/uvvis/ik/kernels"_json_pointer;
  expected_number = 1;
  EXPECT_EQ(SpiceQL::getKernelsAsVector(config_eval_res[pointer]).size(), expected_number);
  EXPECT_EQ(testConfig[pointer.to_string()].size(), expected_number);

  pointer = "/uvvis/iak/kernels"_json_pointer;
  expected_number = 4;
  EXPECT_EQ(SpiceQL::getKernelsAsVector(config_eval_res[pointer]).size(), expected_number);
  EXPECT_EQ(testConfig[pointer.to_string()].size(), 1);
}


TEST_F(LroKernelSet, FrameListCacheMatchesConfig) {
  Inventory::create_database();

  vector<string> fromConfig;
  json globalConf = Config().globalConf();
  for (auto& f : globalConf.items()) {
    fromConfig.push_back(f.key());
  }
  sort(fromConfig.begin(), fromConfig.end());

  vector<string> fromCache = frameList();
  sort(fromCache.begin(), fromCache.end());

  EXPECT_EQ(fromCache, fromConfig);
  EXPECT_FALSE(fromCache.empty());
}


TEST_F(LroKernelSet, FrameCodeNameCacheBidirectional) {
  Inventory::create_database();

  EXPECT_EQ(Inventory::getFrameNameFromCache(-85), "LRO");
  EXPECT_EQ(Inventory::getFrameCodeFromCache("LRO"), -85);

  EXPECT_EQ(Inventory::getFrameNameFromCache(-85600), "LRO_LROCNACL");
  EXPECT_EQ(Inventory::getFrameCodeFromCache("LRO_LROCNACL"), -85600);

  EXPECT_EQ(Inventory::getFrameCodeFromCache("lro"), -85);

  EXPECT_EQ(Inventory::getFrameNameFromCache(0), "");
  EXPECT_EQ(Inventory::getFrameCodeFromCache("NOT_A_FRAME"), 0);
}



// Entries resolved through deps have to search the directory of the entry
// that provides the kernels, not the whole data area. resolveConfigDependencies
// erases "deps", so this used to fall back to searching everything for any
// entry without a directory of its own (e.g. osirisrex's ocams).
TEST_F(TempTestingFiles, ConfigDependencyKernelRoots) {
  const char *prevRoot = getenv("SPICEROOT");
  string savedRoot = prevRoot ? prevRoot : "";
  setenv("SPICEROOT", tempDir.c_str(), true);

  vector<string> files = {
    "parent/kernels/ck/p_sc_v01.bc",
    "parent/kernels/fk/p_sc_v01.bc",        // copy of the CK in another type dir
    "parent/kernels/fk/p_v01.tf",
    "parent/kernels/fk/sub_struct_v01.bc",
    "parent/kernels/ck/sub_struct_v01.bc",  // copy of the struct kernel
    "parent/kernels/pck/pck00010.tpc",
    "parent/kernels/iak/inst_addendum_v01.ti",
    "other/kernels/pck/pck00011.tpc",       // newer generic kernel, other mission
    "other/kernels/fk/body_v01.tf"          // only exists under another mission
  };
  for (auto &f : files) {
    fs::create_directories((tempDir / f).parent_path());
    fs::ofstream((tempDir / f).string()).close();
  }

  json conf = {
    {"parent", {
      {"ck", {{"reconstructed", {{"kernels", {"p_sc_v[0-9]{2}.bc$"}}}}}},
      {"fk", {{"kernels", {"p_v[0-9]{2}.tf$"}}}},
      {"pck", {{"kernels", {"pck[0-9]{5}.tpc$"}}}}
    }},
    {"inst", {
      {"iak", {{"kernels", {"inst_addendum_v[0-9]{2}.ti$"}}}},
      {"deps", {"/parent"}}
    }},
    {"subinst", {
      {"fk", {{"kernels", {"sub_struct_v[0-9]{2}.bc$"}}}},
      {"deps", {"/inst"}}
    }},
    {"body", {
      {"fk", {{"kernels", {"body_v[0-9]{2}.tf$"}}}},
      {"deps", {"/parent"}}
    }}
  };
  fs::path confFile = tempDir / "deps_test.json";
  fs::ofstream(confFile.string()) << conf.dump();

  Config testConfig(confFile.string());
  auto kernels = [&](string pointer) {
    vector<string> found = getKernelsAsVector(testConfig.get(pointer));
    for (auto &k : found) {
      k = fs::relative(k, tempDir).generic_string();
    }
    sort(found.begin(), found.end());
    return found;
  };

  // Inherited types are searched in the provider's type directory
  EXPECT_EQ(kernels("/inst/ck"), vector<string>({"parent/kernels/ck/p_sc_v01.bc"}));
  EXPECT_EQ(kernels("/inst/pck"), vector<string>({"parent/kernels/pck/pck00010.tpc"}));
  // An entry's own types without a directory search where its deps lead
  EXPECT_EQ(kernels("/inst/iak"), vector<string>({"parent/kernels/iak/inst_addendum_v01.ti"}));
  // ... through more than one level, merged with what it inherits
  EXPECT_EQ(kernels("/subinst/fk"), vector<string>({"parent/kernels/fk/p_v01.tf",
                                                    "parent/kernels/fk/sub_struct_v01.bc"}));
  // Per regex: the inherited one resolves in the provider, the own one isn't in
  // the deps' directory so falls back to the whole data area
  EXPECT_EQ(kernels("/body/fk"), vector<string>({"other/kernels/fk/body_v01.tf",
                                                 "parent/kernels/fk/p_v01.tf"}));
  // An entry with its own directory is unchanged
  EXPECT_EQ(kernels("/parent/pck"), vector<string>({"parent/kernels/pck/pck00010.tpc"}));

  if (prevRoot) setenv("SPICEROOT", savedRoot.c_str(), true);
  else unsetenv("SPICEROOT");
}
