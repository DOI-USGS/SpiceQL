#include <gtest/gtest.h>

#include <ghc/fs_std.hpp>
#include <chrono>
#include <fstream>
#include <utility>
#include <algorithm>
#include <set>

using namespace std::chrono;

#include "TestUtilities.h"

#include <SpiceQL/utils.h>
#include "Fixtures.h"
#include <SpiceQL/spice_types.h>
#include <SpiceQL/config.h>
#include <SpiceUsr.h>
#include <SpiceQL/memo.h>
#include <SpiceQL/query.h>
#include <SpiceQL/inventory.h>
#include <SpiceQL/io.h>
#include <SpiceQL/api.h>

#include <SpiceQL/spiceql_logging.h>

using namespace SpiceQL;


TEST(UtilTests, findKeywords) {
  Kernel k(fs::absolute("data/msgr_mdis_v010.ti"));

  nlohmann::json res = findKeywords("*");
  EXPECT_EQ(res.at("INS-236810_FOV_SHAPE"), "RECTANGLE");
  EXPECT_EQ(res.at("INS-236800_WAVELENGTH_RANGE")[1], 1040);
  EXPECT_EQ(res.at("INS-236800_IFOV"), 179.6);
}


TEST(UtilTests, findKeyInJson) {
  nlohmann::ordered_json j = R"(
    {
      "me" : "test",
      "l1a" : {
        "l2a" : 1,
        "me" : 2, 
        "l2b" : {
          "l3a" : "yay", 
          "me" : 1
        }
      }
    })"_json;

  std::vector<nlohmann::json::json_pointer> res = findKeyInJson(j, "me", true);

  EXPECT_EQ(res.at(0).to_string(), "/l1a/l2b/me");
  EXPECT_EQ(res.at(1).to_string(), "/l1a/me");
  EXPECT_EQ(res.at(2).to_string(), "/me");
}


TEST(UtilTests, resolveConfigDependencies) {
  nlohmann::json baseConfig = R"(
  {
    "mission_1" : {
      "mission_key" : {
        "array_key" : ["array_1", "array_2"]
      },
      "deps" : ["/mission_2/bad_key"]
    },
    "mission_2" : {
      "nested_key" : {
        "value_key" : "value_1"
      },
      "bad_key" : {
        "bad_nested_key" : "bad_value"
      }
    },
    "instrument" : {
      "instrument_key" : {
        "dummy_key" : "dummy_1"
      },
      "nested_key" : {
        "value_key" : "value_2",
        "deps" : ["/mission_2/nested_key"]
      },
      "deps" : ["/mission_1"]
    }
  })"_json;

  nlohmann::json resolvedConfig = baseConfig["instrument"];
  resolveConfigDependencies(resolvedConfig, baseConfig);

  nlohmann::json expectedConfig = R"(
  {
    "instrument_key" : {
      "dummy_key" : "dummy_1"
    },
    "mission_key" : {
      "array_key" : ["array_1", "array_2"]
    },
    "bad_nested_key" : "bad_value",
    "nested_key" : {
      "value_key" : ["value_1", "value_2"]
    }
  })"_json;
  EXPECT_EQ(resolvedConfig, expectedConfig);
}


TEST(UtilTests, resolveConfigDependenciesLoop) {
  nlohmann::json baseConfig = R"(
  {
    "Thing_1" : {
      "deps" : ["/Thing_2"]
    },
    "Thing_2" : {
      "deps" : ["/Thing_1"]
    }
  })"_json;

  nlohmann::json resolvedConfig = baseConfig["Thing_1"];
  EXPECT_THROW(resolveConfigDependencies(resolvedConfig, baseConfig), invalid_argument);
}


TEST(UtilTests, mergeConfigs) {
  nlohmann::json baseConfig = R"({
    "ck" : {
      "predict" : {
        "kernels" : "predict_ck_1.bc"
      },
      "reconstructed" : {
        "kernels" : "recon_ck_3.bs"
      },
      "smithed" : {
        "kernels" : ["smithed_ck_2.bs", "smithed_ck_3.bs"]
      }
    },
    "ik" : {
      "kernels" : "ik_1.ti"
    }
  })"_json;

  nlohmann::json mergeConfig = R"({
    "ck" : {
      "reconstructed" : {
        "kernels" : ["recon_ck_1.bc", "recon_ck_2.bc"]
      },
      "smithed" : {
        "kernels" : "smithed_ck_1.bs"
      }
    },
    "spk" : {
      "predict" : {
        "kernels" : "predict_spk_1.bsp"
      }
    },
    "sclk" : {
      "kernels" : "sclk_1.tsc"
    },
    "fk" : {
      "kernels" : "fk_1.tsc"
    }
  })"_json;

  mergeConfigs(baseConfig, mergeConfig);

  EXPECT_EQ(baseConfig["ck"]["predict"]["kernels"], "predict_ck_1.bc");
  EXPECT_EQ(baseConfig["ck"]["reconstructed"]["kernels"], nlohmann::json({"recon_ck_1.bc","recon_ck_2.bc","recon_ck_3.bs"}));
  EXPECT_EQ(baseConfig["ck"]["smithed"]["kernels"], nlohmann::json({"smithed_ck_1.bs","smithed_ck_2.bs","smithed_ck_3.bs"}));
  EXPECT_EQ(baseConfig["spk"]["predict"]["kernels"], "predict_spk_1.bsp");
  EXPECT_EQ(baseConfig["sclk"]["kernels"], "sclk_1.tsc");
  EXPECT_EQ(baseConfig["fk"]["kernels"], "fk_1.tsc");
  EXPECT_EQ(baseConfig["ik"]["kernels"], "ik_1.ti");

  nlohmann::json objectConfig = R"({
    "testkey" : {}
  })"_json;

  nlohmann::json valueConfig = R"({
    "testkey" : "testvalue"
  })"_json;

  EXPECT_THROW(mergeConfigs(objectConfig, valueConfig), std::invalid_argument);
  EXPECT_THROW(mergeConfigs(valueConfig, objectConfig), std::invalid_argument);
}

TEST(UtilTests, eraseAtPointer) {
  nlohmann::json baseJ = R"(
  {
    "outer_key" : {
      "middle_key" : {
        "inner_key" : {
          "value_to_erase" : "dummy"
        },
        "extra_inner_key" : "dummy"
      },
      "extra_middle_key" : "dummy"
    },
    "extra_outer_key" : "dummy"
  })"_json;

  nlohmann::json j = baseJ;
  size_t numErased = eraseAtPointer(j, nlohmann::json::json_pointer("/outer_key/middle_key/inner_key/value_to_erase"));
  EXPECT_EQ(numErased, 1);
  nlohmann::json expected = R"(
  {
    "outer_key" : {
      "middle_key" : {
        "inner_key" : {
        },
        "extra_inner_key" : "dummy"
      },
      "extra_middle_key" : "dummy"
    },
    "extra_outer_key" : "dummy"
  })"_json;
  EXPECT_EQ(j, expected);

  j = baseJ;
  numErased = eraseAtPointer(j, nlohmann::json::json_pointer("/outer_key/middle_key/bad_key"));
  EXPECT_EQ(numErased, 0);
  EXPECT_EQ(j, baseJ);
}


TEST_F(TempTestingFiles, GetRootDependency) {
  std::string folder = tempDir;
  folder += "/mission_2";
  ASSERT_TRUE(fs::create_directory(folder));

  nlohmann::json baseConfig = R"(
  {
    "mission_1" : {
      "deps" : ["/mission_2"]
    },
    "mission_2" : {
    },
    "instrument" : {
      "deps" : ["/mission_1"]
    }
  })"_json;
  
  std::string rootPointer = getRootDependency(baseConfig, "/instrument");
  ASSERT_TRUE(fs::remove(folder));
  EXPECT_EQ(rootPointer, "/mission_2");
}


TEST_F(TempTestingFiles, checkNaifErrors) {
  checkNaifErrors();
  furnsh_c("does/not/exist");

  // furnsh has errored, but we wont get anything until we check for it.
  try { 
    checkNaifErrors();
    FAIL() << "Should throw" << std::endl;
  }
  catch (runtime_error &e) {
    EXPECT_PRED_FORMAT2(spiceql::AssertExceptionMessage, e, "The attempt to load \"does/not/exist\" by the routine FURNSH failed.");
  }
}


TEST(UtilTests, testGetPathsFromRegex) {
  // create a temp work area 
  fs::path temp = fs::temp_directory_path() / SpiceQL::gen_random(10); 
  fs::create_directories(temp);

  // create some files 
  fstream fs;
  
  fs.open((temp/"test12345.ti").string(), ios::out);
  fs.close();
  fs.open((temp/"test44444.ti").string(), ios::out);
  fs.close();
  fs.open((temp/"test55555.ti").string(), ios::out);
  fs.close();

  fs.open((temp/"test1.spk").string(), ios::out);
  fs.close();
  fs.open((temp/"test2.spk").string(), ios::out);
  fs.close();


  nlohmann::json kernels = R"( ["test[0-9]{5}.ti", "test[0-9].spk"] )"_json;
  std::vector<std::vector<std::string>> res; 
  res = getPathsFromRegex(temp, jsonArrayToVector(kernels));

  // just enforce the shape
  EXPECT_EQ(res.size(), 2); 
  EXPECT_EQ(res.at(0).size(), 3); 
  EXPECT_EQ(res.at(1).size(), 2); 
 
}


TEST(UtilTests, testGetPathsFromRegexSingleRegex) {
  // create a temp work area 
  fs::path temp = fs::temp_directory_path() / SpiceQL::gen_random(10); 
  fs::create_directories(temp);

  // create some files 
  fstream fs;
  fs.open((temp/"test1.spk").string(), ios::out);
  fs.close();
  fs.open((temp/"test2.spk").string(), ios::out);
  fs.close();

  nlohmann::json kernels = R"( ["test[0-9].spk"] )"_json;
  std::vector<std::vector<std::string>> res; 
  res = getPathsFromRegex(temp, jsonArrayToVector(kernels));

  // just enforce the shape, this should still be "2D"
  EXPECT_EQ(res.size(), 1); 
  EXPECT_EQ(res.at(0).size(), 2); 
}


// A kernel's position in the list is its load priority, so the order must not
// depend on directory iteration. Matches ISIS's kerneldbgen (sorted by name),
// where the kernel listed last wins an overlap, e.g. the newest OD solution.
TEST(UtilTests, testGetPathsFromRegexSortedByName) {
  fs::path temp = fs::temp_directory_path() / SpiceQL::gen_random(10);
  fs::create_directories(temp / "sub");

  // created out of order, plus a same-named file in a subdirectory
  vector<string> names = {"orx_190201_190327_190315_od110_v1.bsp",
                          "orx_180801_190302_181218_od077_v1.bsp",
                          "orx_181231_190305_190215_od099_v1.bsp",
                          "orx_181203_190302_190104_od085_v1.bsp"};
  for (auto &name : names) {
    fstream f((temp / name).string(), ios::out);
  }
  fstream((temp / "sub" / names[2]).string(), ios::out);

  vector<vector<string>> res = getPathsFromRegex(temp, {"orx_.*_od[0-9]{3}_v[0-9].bsp$"});

  ASSERT_EQ(res.size(), 1);
  vector<string> expected = {
    (temp / "orx_180801_190302_181218_od077_v1.bsp").string(),
    (temp / "orx_181203_190302_190104_od085_v1.bsp").string(),
    (temp / "orx_181231_190305_190215_od099_v1.bsp").string(),
    (temp / "sub" / "orx_181231_190305_190215_od099_v1.bsp").string(),
    (temp / "orx_190201_190327_190315_od110_v1.bsp").string()
  };
  EXPECT_EQ(res.at(0), expected);

  fs::remove_all(temp);
}


TEST(UtilTests, testJson2DArrayTo2DVector) { 
  nlohmann::json arrays = R"({
      "2D Array" : [["1.bc", "2.bc", "3.bc"], ["1.bc", "2.bc"]],
      "string" : "1.bc",
      "1D Array" : ["1.bc", "2.bc", "3.bc"]
  })"_json; 

  vector<vector<string>> res = json2DArrayTo2DVector(arrays["2D Array"]);
  ASSERT_EQ(res.size(), 2);
  ASSERT_EQ(res.at(0).size(), 3);
  ASSERT_EQ(res.at(1).size(), 2);

  vector<string> truth = {"1.bc", "2.bc", "3.bc"}; 
  EXPECT_THAT(res.at(0), truth);
  truth = {"1.bc", "2.bc"}; 
  EXPECT_THAT(res.at(1), truth);

  res = json2DArrayTo2DVector(arrays["string"]);
  ASSERT_EQ(res.size(), 1);
  ASSERT_EQ(res.at(0).size(), 1);
  ASSERT_EQ(res.at(0).at(0), "1.bc"); 


  try { 
    res = json2DArrayTo2DVector(arrays["1D Array"]);
    FAIL() << "Should throw" << std::endl;
  }
  catch (invalid_argument &e) {
    EXPECT_PRED_FORMAT2(spiceql::AssertExceptionMessage, e, "Input json is not a valid 2D Json array:");
  } 
}


TEST_F(LroKernelSet, UnitTestGetTargetStates) {
  vector<double> ets = {110000000, 110000001};
  auto [resStates, kernels] = getTargetStates(ets, "LRO", "LRO", "J2000", "NONE", "lroc", {"smithed"}, {"smithed"});

  EXPECT_EQ(resStates.size(), 2);
  ASSERT_EQ(resStates.at(0).size(), 7);
  EXPECT_DOUBLE_EQ(resStates.at(0)[0], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[1], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[2], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[3], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[4], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[5], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[6], 0.0);
}

TEST_F(LroKernelSet, UnitTestGetTargetStatesRanged) {
  vector<double> ets = {110000000, 110000001};
  auto [resStates, kernels] = getTargetStatesRanged(ets[0], ets[1], 2, "LRO", "LRO", "J2000", "NONE", "lroc", {"smithed"}, {"smithed"});

  EXPECT_EQ(resStates.size(), 2);
  ASSERT_EQ(resStates.at(0).size(), 7);
  EXPECT_DOUBLE_EQ(resStates.at(0)[0], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[1], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[2], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[3], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[4], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[5], 0.0);
  EXPECT_DOUBLE_EQ(resStates.at(0)[6], 0.0);
}

TEST_F(LroKernelSet, UnitTestGetTargetState) {
  nlohmann::json testKernelJson;
  testKernelJson["kernels"] = {{ckPath1}, {ckPath2}, {spkPath1}, {spkPath2}, {spkPath3}, {ikPath2}, {fkPath}};
  KernelSet testSet(testKernelJson);

  double et = 110000000;
  vector<double> resStates = getTargetState(et, "LRO", "MOON", "J2000", "NONE");

  EXPECT_EQ(resStates.size(), 7);
  EXPECT_NEAR(resStates[0], 0.0, 1e-14);
  EXPECT_NEAR(resStates[1], 0.0, 1e-14);
  EXPECT_NEAR(resStates[2], 0.0, 1e-14);
  EXPECT_NEAR(resStates[3], 0.0, 1e-14);
  EXPECT_NEAR(resStates[4], 0.0, 1e-14);
  EXPECT_NEAR(resStates[5], 0.0, 1e-14);
  EXPECT_NEAR(resStates[6], 0.0, 1e-14);
}

TEST_F(LroKernelSet, UnitTestGetTargetOrientationsRanged) {
  vector<double> ets = {110000000, 110000001};
  auto [resOrientations, kernels] = getTargetOrientationsRanged(ets[0], ets[1], 2, 1, -85000, "lroc");

  EXPECT_EQ(resOrientations.size(), 2);
  ASSERT_EQ(resOrientations.at(0).size(), 7);
  EXPECT_NEAR(resOrientations.at(0)[0], 0.2886751, 1e-7);
  EXPECT_NEAR(resOrientations.at(0)[1], -0.2886751, 1e-7);
  EXPECT_NEAR(resOrientations.at(0)[2], -0.5773503, 1e-7);
  EXPECT_NEAR(resOrientations.at(0)[3], -0.7071068, 1e-7);
}

TEST_F(LroKernelSet, UnitTestGetTargetOrientations) {
  vector<double> ets = {110000000};
  auto [resOrientations, kernels] = getTargetOrientations(ets, 1, -85000, "lroc");

  EXPECT_EQ(resOrientations.size(), 1);
  ASSERT_EQ(resOrientations.at(0).size(), 7);
  EXPECT_NEAR(resOrientations.at(0)[0], 0.2886751, 1e-7);
  EXPECT_NEAR(resOrientations.at(0)[1], -0.2886751, 1e-7);
  EXPECT_NEAR(resOrientations.at(0)[2], -0.5773503, 1e-7);
  EXPECT_NEAR(resOrientations.at(0)[3], -0.7071068, 1e-7);
}


TEST_F(LroKernelSet, UnitTestGetTargetOrientationsMoonME) {
  vector<double> ets = {110000000};
  // mission omitted — inferMission({}, {31001, 1}) must resolve "moon" via the
  // frame cache (moon_080317.tf furnishes MOON_ME=31001) + aliasMap entry.
  auto [resOrientations, kernels] = getTargetOrientations(ets, 31001, 1);

  ASSERT_EQ(resOrientations.size(), 1);
  ASSERT_EQ(resOrientations.at(0).size(), 7);
  // moon_080317.tf in the test fixture defines MOON_ME as an identity rotation
  // from J2000, so the result is the identity quaternion [1, 0, 0, 0].
  EXPECT_NEAR(resOrientations.at(0)[0], 1.0, 1e-7);
  EXPECT_NEAR(resOrientations.at(0)[1], 0.0, 1e-7);
  EXPECT_NEAR(resOrientations.at(0)[2], 0.0, 1e-7);
  EXPECT_NEAR(resOrientations.at(0)[3], 0.0, 1e-7);
}


TEST_F(LroMocQualityKernelSet, UnitTestGetTargetOrientationsBusToMoonMENoMission) {
  vector<double> ets = {110000000};
  auto [resOrientations, kernels] = getTargetOrientations(ets, -85000, 31001);

  ASSERT_EQ(resOrientations.size(), 1);
  ASSERT_EQ(resOrientations.at(0).size(), 7);
  double norm = 0;
  for (int i = 0; i < 4; i++) norm += resOrientations.at(0)[i] * resOrientations.at(0)[i];
  EXPECT_NEAR(norm, 1.0, 1e-6);

  std::set<string> cks, fks;
  for (auto &k : kernels["ck"]) cks.insert(fs::path(k.get<string>()).filename().string());
  for (auto &k : kernels["fk"]) fks.insert(fs::path(k.get<string>()).filename().string());
  EXPECT_TRUE(cks.count("moc42r_1111111_1111111_v01.bc"));
  EXPECT_TRUE(fks.count("moon_080317.tf"));
}


TEST_F(LroKernelSet, UnitTestGetTargetOrientation) {
  nlohmann::json testKernelJson;
  testKernelJson["kernels"] = {{ckPath1}, {ckPath2}, {spkPath1}, {spkPath2}, {spkPath3}, {ikPath2}, {fkPath}, {sclkPath}, {lskPath}};
  KernelSet testSet(testKernelJson);

  double et = 110000000;
  vector<double> resOrientation = getTargetOrientation(et, -85000, 1);

  EXPECT_EQ(resOrientation.size(), 7);
  EXPECT_NEAR(resOrientation[0], 0.2886751, 1e-7);
  EXPECT_NEAR(resOrientation[1], 0.2886751, 1e-7);
  EXPECT_NEAR(resOrientation[2], 0.5773503, 1e-7);
  EXPECT_NEAR(resOrientation[3], 0.7071068, 1e-7);
  EXPECT_NEAR(resOrientation[4], 1.0, 1e-7);
  EXPECT_NEAR(resOrientation[5], 1.0, 1e-14);
  EXPECT_NEAR(resOrientation[6], 1.0, 1e-14);
}

class GetRestUrlTest : public EnvVar {
 protected:
  static constexpr const char* kEnvKey = "SPICEQL_REST_URL";

  void setEnvVar(const string& value) { set(kEnvKey, value); }
  void clearEnvVar()                  { clear(kEnvKey); }
};

TEST_F(GetRestUrlTest, ReturnsDefaultUrlWhenEnvVarNotSet) {
  clearEnvVar();
  EXPECT_EQ(getRestUrl(),
            "https://astrogeology.usgs.gov/apis/spiceql/latest/");
}

TEST_F(GetRestUrlTest, ReturnsEnvVarUnchangedWhenTrailingSlashPresent) {
  setEnvVar("https://example.com/spiceql/");
  EXPECT_EQ(getRestUrl(), "https://example.com/spiceql/");
}

TEST_F(GetRestUrlTest, AppendsTrailingSlashWhenMissing) {
  setEnvVar("https://example.com/spiceql");
  EXPECT_EQ(getRestUrl(), "https://example.com/spiceql/");
}

TEST_F(GetRestUrlTest, HandlesEmptyEnvVar) {
  setEnvVar("");
  EXPECT_EQ(getRestUrl(), "/");
}


static vector<std::pair<string, string>> loadAliasPairs() {
  vector<std::pair<string, string>> pairs;

  std::set<string> aliasKeys;
  std::ifstream ifs((fs::path(_SOURCE_PREFIX) / "SpiceQL" / "aliasMap.json").string());
  nlohmann::json j;
  ifs >> j;
  for (auto &[mission, aliases] : j.items()) {
    for (auto &alias : aliases) {
      pairs.emplace_back(alias.get<string>(), mission);
      aliasKeys.insert(toUpper(alias.get<string>()));
    }
  }

  fs::path dbDir = fs::path(_SOURCE_PREFIX) / "SpiceQL" / "db";
  for (const auto &entry : fs::directory_iterator(dbDir)) {
    if (entry.path().extension() != ".json") continue;
    std::ifstream dbifs(entry.path().string());
    nlohmann::json dbj;
    dbifs >> dbj;
    for (auto &[key, val] : dbj.items()) {
      if (aliasKeys.count(toUpper(key))) continue;
      pairs.emplace_back(key, key);
    }
  }

  return pairs;
}


class InferMissionAlias : public ::testing::TestWithParam<std::pair<string, string>> {
  protected:
    void SetUp() override {
      // Point at the shared cache dir (other suites may have changed the env)
      // and load the real alias map so alias resolution covers all missions.
      fs::path dir = frameCacheDir();
      setenv("SPICEROOT", dir.c_str(), true);
      setenv("SPICEQL_CACHE_DIR", dir.c_str(), true);
      setenv("SPICEQL_DEV_DB", "TRUE", true);
      load_aliases((fs::path(_SOURCE_PREFIX) / "SpiceQL" / "aliasMap.json").string());
    }
};


TEST_P(InferMissionAlias, ResolvesToMission) {
  const auto &[alias, expectedMission] = GetParam();
  EXPECT_EQ(inferMission({alias}, {}), expectedMission)
      << "alias '" << alias << "' should infer mission '" << expectedMission << "'";
}


TEST_P(InferMissionAlias, ResolvesCaseInsensitively) {
  const auto &[alias, expectedMission] = GetParam();
  string upper = toUpper(alias);
  EXPECT_EQ(inferMission({upper}, {}), expectedMission)
      << "upper-cased alias '" << upper << "' should infer mission '" << expectedMission << "'";
}


INSTANTIATE_TEST_SUITE_P(AllMissions, InferMissionAlias,
                         ::testing::ValuesIn(loadAliasPairs()));


TEST_F(InferMissionAlias, FrameCacheGeneratedCorrectly) {
  vector<string> frames = Inventory::getFrameList();
  EXPECT_FALSE(frames.empty());
  for (const string &expected : {string("base"), string("mro"), string("ctx"), string("lroc")}) {
    EXPECT_NE(std::find(frames.begin(), frames.end(), expected), frames.end())
        << "frame list missing config key '" << expected << "'";
  }

  // Synthetic FK frames cached and bidirectional.
  EXPECT_EQ(Inventory::getFrameNameFromCache(-74021), "MRO_CTX");
  EXPECT_EQ(Inventory::getFrameCodeFromCache("MRO_CTX"), -74021);
  EXPECT_EQ(Inventory::getFrameNameFromCache(-74), "MRO");
  EXPECT_EQ(Inventory::getFrameCodeFromCache("MRO"), -74);
}


TEST_F(LroKernelSet, EmptyInputsReturnEmpty) {
  EXPECT_EQ(inferMission({}, {}), "");
  EXPECT_EQ(inferMission({""}, {}), "");
  EXPECT_EQ(inferMission({""}, {0}), "");
}


TEST_F(LroKernelSet, UnknownInputsReturnEmpty) {
  EXPECT_EQ(inferMission({"NOT_A_REAL_INSTRUMENT"}, {}), "");
  EXPECT_EQ(inferMission({"NOT_A_REAL_INSTRUMENT"}, {-999}), "");
}


TEST_F(LroKernelSet, FirstMatchingNameCandidateWins) {
  // Unresolvable first, resolvable second -> second is used.
  EXPECT_EQ(inferMission({"NOT_A_REAL_INSTRUMENT", "MRO_CTX"}, {}), "ctx");
  // Resolvable first short-circuits regardless of later candidates.
  EXPECT_EQ(inferMission({"MRO_CTX", "CASSINI_ISS_NAC"}, {}), "ctx");
  // Empty candidates are skipped.
  EXPECT_EQ(inferMission({"", "MRO_CTX"}, {}), "ctx");
}


class InferMissionFromCode : public ::testing::Test {
  protected:
    void SetUp() override {
      fs::path dir = frameCacheDir();
      setenv("SPICEROOT", dir.c_str(), true);
      setenv("SPICEQL_CACHE_DIR", dir.c_str(), true);
      setenv("SPICEQL_DEV_DB", "TRUE", true);
      load_aliases((fs::path(_SOURCE_PREFIX) / "SpiceQL" / "aliasMap.json").string());
    }
};


TEST_F(InferMissionFromCode, SpacecraftCodeResolves) {
  // -85 -> "LRO" -> "lro"
  EXPECT_EQ(inferMission({}, {-85}), "lro");
}


TEST_F(InferMissionFromCode, SpacecraftBusCodeResolvesToCkOwner) {
  // -85000 -> "LRO_SC_BUS" (cache) -> alias -> "moc", which owns the bus CKs
  EXPECT_EQ(inferMission({}, {-85000}), "moc");
}


TEST_F(InferMissionFromCode, InstrumentCodeResolvesViaName) {
  // -85600 -> "LRO_LROCNACL" (cache) -> alias -> "lroc"
  EXPECT_EQ(inferMission({}, {-85600}), "lroc");
}


TEST_F(InferMissionFromCode, InstrumentCodeFallsBackToBusCode) {
  // No direct name, but the bus code resolves: -85999 / 1000 = -85 -> "lro"
  EXPECT_EQ(inferMission({}, {-85999}), "lro");
}


TEST_F(InferMissionFromCode, ZeroCodeSkipped) {
  EXPECT_EQ(inferMission({}, {0}), "");
}


TEST_F(InferMissionFromCode, NameCandidateTakesPrecedenceOverCode) {
  // String candidates are tried before codes.
  EXPECT_EQ(inferMission({"MRO_CTX"}, {-85}), "ctx");
}

TEST_F(ConfigDirectoryTest, EnvVarResolvesConfigAndAliasMap) {
  set("CONDA_PREFIX", emptyPrefix.string());
  set("SPICEQL_CONFIG_DIR", dbDir.string());

  EXPECT_EQ(getConfigDirectory(), dbDir.string());
  EXPECT_EQ(getAliasMapJsonFile(), aliasMapFile.string());
}

TEST_F(ConfigDirectoryTest, SetConfigDirectoryOverridesEnvVar) {
  set("SPICEQL_CONFIG_DIR", (emptyPrefix / "override_dir").string());
  setConfigDirectory(dbDir.string());

  EXPECT_EQ(getConfigDirectory(), dbDir.string());
  EXPECT_EQ(getAliasMapJsonFile(), aliasMapFile.string());
}

TEST_F(ConfigDirectoryTest, ThrowsWhenNoConfigLocationResolves) {
  // CONDA_PREFIX does not contain db and alias map
  set("CONDA_PREFIX", emptyPrefix.string());

  EXPECT_THROW(getConfigDirectory(), std::runtime_error);
  EXPECT_THROW(getAliasMapJsonFile(), std::runtime_error);
}

TEST_F(ConfigDirectoryTest, EmptyOverrideRestoresFallback) {
  setConfigDirectory(dbDir.string());
  EXPECT_EQ(getConfigDirectory(), dbDir.string());

  setConfigDirectory("");
  set("CONDA_PREFIX", emptyPrefix.string());
  EXPECT_THROW(getConfigDirectory(), std::runtime_error);
}


TEST_F(TempTestingFiles, UnitTestGetKernelCoverage) {
  fs::path spkPath = static_cast<fs::path>(getenv("SPICEROOT")) / "coverage_test.bsp";

  // Body -85: two overlapping segments, then a gap, then a third segment,
  // written out of time order. Body 301 is positive and should be skipped.
  // Written with spkw13_c directly since writeSpk only writes the first segment.
  struct Seg { int body; int center; double start; double stop; };
  std::vector<Seg> segs = {{-85, 301, 400, 500}, {-85, 301, 100, 200},
                           {-85, 301, 150, 250}, {301, 3, 100, 500}};

  SpiceInt handle;
  spkopn_c(spkPath.string().c_str(), "coverage test", 0, &handle);
  for (auto &seg : segs) {
    SpiceDouble states[2][6] = {{1, 2, 3, 0.1, 0.2, 0.3}, {4, 5, 6, 0.4, 0.5, 0.6}};
    SpiceDouble epochs[2] = {seg.start, seg.stop};
    spkw13_c(handle, seg.body, seg.center, "J2000", seg.start, seg.stop, "SEG", 1, 2, states, epochs);
  }
  spkcls_c(handle);
  checkNaifErrors();

  KernelCoverage coverage = getKernelCoverage(spkPath);

  // The overlapping segments merge into one interval and the gap splits it.
  std::vector<double> expectedIntervalStarts = {100, 400};
  std::vector<double> expectedIntervalStops = {250, 500};
  std::vector<int> expectedIntervalCodes = {-85, -85};
  EXPECT_EQ(coverage.interval_starts, expectedIntervalStarts);
  EXPECT_EQ(coverage.interval_stops, expectedIntervalStops);
  EXPECT_EQ(coverage.interval_body_codes, expectedIntervalCodes);

  // The bounds come from the same read and match the bounds-only read.
  std::pair<double, double> bounds = getKernelStartStopTimes(spkPath);
  EXPECT_EQ(coverage.start_time, bounds.first);
  EXPECT_EQ(coverage.stop_time, bounds.second);
}


TEST_F(LroKernelSet, UnitTestGetKernelCoverageCkGap) {
  Kernel lsk(lskPath);
  Kernel sclk(sclkPath);

  // One segment with two interpolation intervals and a gap between them
  fs::path ckPath = root / "ck" / "coverage_gap.bc";
  std::vector<double> ets = {110000000, 112000000, 118000000, 120000000};
  std::vector<double> ticks(ets.size());
  for (size_t i = 0; i < ets.size(); i++) {
    sce2c_c(-85, ets[i], &ticks[i]);
  }
  SpiceDouble quats[4][4] = {{1, 0, 0, 0}, {1, 0, 0, 0}, {1, 0, 0, 0}, {1, 0, 0, 0}};
  SpiceDouble starts[2] = {ticks[0], ticks[2]};

  SpiceInt handle;
  ckopn_c(ckPath.string().c_str(), "coverage gap", 0, &handle);
  ckw03_c(handle, ticks[0], ticks[3], -85000, "J2000", SPICEFALSE, "GAP",
          4, ticks.data(), quats, NULL, 2, starts);
  ckcls_c(handle);
  checkNaifErrors();

  KernelCoverage coverage = getKernelCoverage(ckPath);

  ASSERT_EQ(coverage.interval_starts.size(), 2);
  EXPECT_NEAR(coverage.interval_starts[0], 110000000, 1e-3);
  EXPECT_NEAR(coverage.interval_stops[0], 112000000, 1e-3);
  EXPECT_NEAR(coverage.interval_starts[1], 118000000, 1e-3);
  EXPECT_NEAR(coverage.interval_stops[1], 120000000, 1e-3);
  EXPECT_EQ(coverage.interval_body_codes, std::vector<int>({-85000, -85000}));

  std::pair<double, double> bounds = getKernelStartStopTimes(ckPath);
  EXPECT_EQ(coverage.start_time, bounds.first);
  EXPECT_EQ(coverage.stop_time, bounds.second);
}
