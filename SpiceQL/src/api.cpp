#include <exception>
#include <fstream>
#include <sstream>
#include <cmath>
#include <cstring>
#include <cstdlib>

#include <SpiceUsr.h>
#include <SpiceZfc.h>
#include <SpiceZmc.h>

#include <ghc/fs_std.hpp>

#include <fmt/format.h>
#include <fmt/compile.h>
#include <fmt/ranges.h>

#include <nlohmann/json.hpp>
#include <SpiceQL/spiceql_logging.h>

#include <SpiceQL/query.h>
#include <SpiceQL/spice_types.h>
#include <SpiceQL/utils.h>
#include <SpiceQL/inventory.h>
#include <SpiceQL/api.h>
#if !defined(_WIN32) && !defined(SPICEQL_WASM)
// restincurl is the vendored HTTP client used for the remote REST web-service
// mode. It is POSIX-only (select/pipe/unistd), so it is not compiled on Windows.
// The WASM build does not support the remote REST transport (useWeb=true throws;
// see spiceAPIQuery below), so libcurl/restincurl is excluded entirely.
#include <SpiceQL/restincurl.h>
#endif
#include <SpiceQL/config.h>
#include <SpiceQL/alias_map.h>

#include "utcet.h"

using json = nlohmann::json;
using namespace std;

namespace SpiceQL {

    double default_StartTime = -std::numeric_limits<double>::max();
    double default_StopTime = std::numeric_limits<double>::max();
    vector<string> default_KernelQualities = {"smithed", "reconstructed"};
    
    std::string getSpiceqlName(const std::string& name) {
        return AliasMap::instance().getSpiceqlName(name);
    }

    void addAliasKey(const std::string& key, const std::string& value) {
        AliasMap::instance().addAliasKey(key, value);
    }

    nlohmann::json getAliasMap() {
        return AliasMap::instance().getAliasMap();
    }

    void setAliasMap(const nlohmann::json& newAliasMap) {
        AliasMap::instance().setAliasMap(newAliasMap);
    }

    std::string url_encode(const std::string &value) {
        std::ostringstream escaped;
        escaped.fill('0');
        escaped << std::hex;

        for (std::string::const_iterator i = value.begin(), n = value.end(); i != n; ++i) {
            std::string::value_type c = (*i);

            // Keep alphanumeric and other accepted characters intact
            if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '&' || c == '/' || c == '?' || c == '=' || c == ':') {
                escaped << c;
                continue;
            }

            if (c == '"'){
                continue;
            }

            // Any other characters are percent-encoded
            escaped << std::uppercase;
            escaped << '%' << std::setw(2) << int((unsigned char) c);
            escaped << std::nouppercase;
        }

        return escaped.str();
    }

    json spiceAPIQuery(std::string functionName, json args, std::string method){
#if defined(SPICEQL_WASM)
        // useWeb=true is not supported in the WASM build. Routing the in-process
        // REST call through the browser's fetch() would require suspending the
        // wasm stack to await the async response (JSPI/Asyncify). JSPI can only
        // suspend through Embind functions tagged with the emscripten::async
        // policy, which forces every such function to return a Promise -- that
        // would make the entire synchronous JS API async. ASYNCIFY=1 (which needs
        // no per-function wrapper) is incompatible with the -fwasm-exceptions ABI
        // CSPICE requires. So there is no way to offer useWeb=true here without
        // breaking the synchronous API.
        //
        // Workaround: call the SpiceQL REST service directly from JavaScript
        // (fetch(getRestUrl() + functionName + "?" + params)) and use the WASM
        // module only for local-kernel work with useWeb=false.
        (void) functionName; (void) args; (void) method;
        throw runtime_error(
            "SpiceQL useWeb=true is not supported in the WASM build. Use local "
            "kernels (useWeb=false), or call the SpiceQL REST service directly "
            "from JavaScript (fetch()) instead.");
#elif defined(_WIN32)
        // The remote REST web-service mode relies on restincurl, which is not
        // yet ported to Windows (see the guarded include above). Local kernel
        // access is unaffected.
        // TODO(oalexan1): port restincurl to winsock to enable useWeb on Windows.
        (void) functionName; (void) args; (void) method;
        throw runtime_error("SpiceQL remote REST mode (useWeb) is not yet supported on Windows.");
#else
        restincurl::Client client;
        // Need to be able to set URL externally
        std::string queryString = getRestUrl() + functionName + "?";

        json j;

        if (method == "GET"){
            SPDLOG_TRACE("spiceAPIQuery GET");
            for (auto x : args.items()) {
                if (x.value().is_null()) {
                    continue;
                }
                queryString+= x.key();
                queryString+= "=";
                queryString+= x.value().dump();
                queryString+= "&";
            }
            SPDLOG_DEBUG("queryString = {}", queryString);
            std::string encodedString = url_encode(queryString);
            SPDLOG_DEBUG("encodedString = {}", encodedString);
            client.Build()->Get(encodedString)
                    .Option(CURLOPT_FOLLOWLOCATION, 1L)
                    .Option(CURLOPT_SSL_VERIFYPEER, 0L)
                    .Option(CURLOPT_TIMEOUT, 180)
                    .AcceptJson()
                    .WithCompletion([&](const restincurl::Result& result) {
                if (result.http_response_code != 200) {
                    SPDLOG_DEBUG("[Failed HTTP request] HTTP Code: {}, Message: {}, Payload: {}", result.http_response_code, result.msg, result.body);
                }
                SPDLOG_DEBUG("GET result body = {}", result.body);
                try { 
                    j = json::parse(result.body);
                } catch (const json::parse_error& e) {
                    SPDLOG_ERROR("Error parsing JSON: {}", e.what());
                    throw runtime_error("Got invalid JSON response from API");
                }
            }).ExecuteSynchronous();
        } else {
            SPDLOG_TRACE("POST");
            client.Build()->Post(queryString)
                    .Option(CURLOPT_FOLLOWLOCATION, 1L)
                    .Option(CURLOPT_SSL_VERIFYPEER, 0L)
                    .Option(CURLOPT_TIMEOUT, 180)
                    .AcceptJson()
                    .WithJson(args.dump())
                    .WithCompletion([&](const restincurl::Result& result) {
                if (result.http_response_code != 200) {
                    SPDLOG_DEBUG("[Failed HTTP request] HTTP Code: {}, Message: {}, Payload: {}", result.http_response_code, result.msg, result.body);
                }
                SPDLOG_DEBUG("POST result = {}", result.body);
                j = json::parse(result.body);
            }).ExecuteSynchronous();
        }
        
        client.CloseWhenFinished();
        client.WaitForFinish();

        // Check is JSON is valid
        if (j.is_null() || !json::accept(j.dump())) {
            throw runtime_error("REST API Response is not a valid JSON.");
        }

        SPDLOG_DEBUG("Response: ", j.dump());
        
        // Check for successful call
        if (!(j["statusCode"] == 200)) {
            throw runtime_error("REST API Error Response: [" + j.dump() + "]");
        }

        return j;
#endif
    }


    pair<vector<vector<double>>, json> getTargetStates(vector<double> ets, string target, string observer, string frame, string abcorr, string mission, 
                                                       vector<string> ckQualities, vector<string> spkQualities, bool useWeb, bool searchKernels, bool fullKernelPath, 
                                                       int limitCk, int limitSpk, vector<string> kernelList) {
        SPDLOG_TRACE("Calling getTargetStates with {}, {}, {}, {}, {}, {}, {}, {}, {}, {}", ets.size(), target, observer, frame, abcorr, mission, ckQualities.size(), spkQualities.size(), useWeb, searchKernels, kernelList.size());
        SPDLOG_TRACE("ets: [{}]", fmt::join(ets, ", "));
        if (useWeb) {
            // @TODO validity checks
            json args = json::object({
                {"target", target},
                {"observer", observer},
                {"frame", frame},
                {"abcorr", abcorr},
                {"ets", ets},
                {"mission", mission},
                {"ckQualities", ckQualities},
                {"spkQualities", spkQualities},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
                });
            // @TODO check that json exists / contains what we're looking for

            // Testing on Safari with the Cassini Notebook, 
            // up to 180 ets could be sent, with a character limit slightly above 4000.
            // To be safe, setting a more conservative 150 ET limit here.
            const int numEtsGetLimit = 150;
            std::string requestMethod = ets.size() <= numEtsGetLimit ? "GET" : "POST";
            json out = spiceAPIQuery("getTargetStates", args, requestMethod);
            vector<vector<double>> kvect = json2DFloatArrayTo2DVector(out["body"]["return"]);
            return make_pair(kvect, out["body"]["kernels"]);
        }

        if (ets.size() < 1) {
            throw invalid_argument("No ephemeris times given."); 
        }

        json ephemKernels = {};

        if (mission.empty()) mission = inferMission({target, observer, frame}, {});

        if (searchKernels) {
            ephemKernels = Inventory::search_for_kernelsets({mission, target, observer, "base"}, {"sclk", "ck", "spk", "pck", "tspk", "lsk", "fk", "iak",  "ik"}, ets.front(), ets.back(), ckQualities, spkQualities, fullKernelPath, limitCk, limitSpk);
            SPDLOG_DEBUG("{} Kernels : {}", mission, ephemKernels.dump(4));
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(ephemKernels, regexk);
        }

        auto start = std::chrono::high_resolution_clock::now();
        KernelSet ephemSet(ephemKernels);

        auto stop = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::microseconds>(stop - start);
        SPDLOG_TRACE("Time in std::chrono::microseconds to furnish kernel sets: {}", duration.count());

        start = std::chrono::high_resolution_clock::now();
        vector<vector<double>> lt_stargs;
        vector<double> lt_starg;
        for (auto et: ets) {
            lt_starg = getTargetState(et, target, observer, frame, abcorr);
            lt_stargs.push_back(lt_starg);
        }

        stop = std::chrono::high_resolution_clock::now();
        duration = std::chrono::duration_cast<std::chrono::microseconds>(stop - start);
        SPDLOG_TRACE("Time in std::chrono::microseconds to get data results: {}", duration.count());

        return {lt_stargs, ephemKernels};
    }

    pair<vector<vector<double>>, json> getTargetStatesRanged(double startEt, 
                                                             double stopEt, 
                                                             int numRecords, 
                                                             string target, 
                                                             string observer, 
                                                             string frame, 
                                                             string abcorr, string mission, 
                                                             vector<string> ckQualities, 
                                                             vector<string> spkQualities, 
                                                             bool useWeb, 
                                                             bool searchKernels, 
                                                             bool fullKernelPath, 
                                                             int limitCk, 
                                                             int limitSpk, 
                                                             vector<string> kernelList) 
    {
        SPDLOG_TRACE("Calling getTargetStatesRanged with {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}", startEt, stopEt, numRecords, target, observer, frame, abcorr, mission, ckQualities.size(), spkQualities.size(), useWeb, searchKernels, kernelList.size());
        if (useWeb) {
            // @TODO validity checks
            json args = json::object({
                {"target", target},
                {"observer", observer},
                {"frame", frame},
                {"abcorr", abcorr},
                {"startEt", startEt},
                {"stopEt", stopEt},
                {"numRecords", numRecords},
                {"mission", mission},
                {"ckQualities", ckQualities},
                {"spkQualities", spkQualities},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
                });
            // @TODO check that json exists / contains what we're looking for
            json out = spiceAPIQuery("getTargetStatesRanged", args);
            vector<vector<double>> kvect = json2DFloatArrayTo2DVector(out["body"]["return"]);
            return make_pair(kvect, out["body"]["kernels"]);
        }

        double etInterval = 0;
        if (numRecords < 1) {
            throw invalid_argument("Number of Ephemeris Time Records was less than 1."); 
        }
        else if (numRecords > 1) {
            etInterval = (stopEt - startEt) / ((double)numRecords - 1);
        }

        auto start = std::chrono::high_resolution_clock::now();

        vector<double> ets(numRecords, 0.0);
        for (int i = 0; i < numRecords; i++) {
            ets[i] = startEt + i*etInterval;
        }

        pair<vector<vector<double>>, json> results = getTargetStates(ets, 
                                                                     target, 
                                                                     observer, 
                                                                     frame, 
                                                                     abcorr, 
                                                                     mission, 
                                                                     ckQualities, 
                                                                     spkQualities, 
                                                                     false, 
                                                                     searchKernels, 
                                                                     fullKernelPath, 
                                                                     limitCk, 
                                                                     limitSpk, 
                                                                     kernelList);

        auto stop = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::microseconds>(stop - start);
        SPDLOG_TRACE("Time in std::chrono::microseconds to get data results: {}", duration.count());

        return results;
    }



    pair<vector<vector<double>>, json> getTargetOrientations(vector<double> ets, int toFrame, int refFrame, string mission, 
                                                             vector<string> ckQualities, bool useWeb, bool searchKernels, bool fullKernelPath, 
                                                             int limitCk, int limitSpk, vector<string> kernelList) {
        SPDLOG_TRACE("Calling getTargetOrientations with {}, {}, {}, {}, {}, {}, {}, {}", ets.size(), toFrame, refFrame, mission, ckQualities.size(), useWeb, searchKernels, kernelList.size());
        SPDLOG_TRACE("ets: [{}]", fmt::join(ets, ", "));
        if (useWeb){
            json args = json::object({
                {"ets", ets},
                {"toFrame", toFrame},
                {"refFrame", refFrame},
                {"mission", mission},
                {"ckQualities", ckQualities},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            const int numEtsGetLimit = 150;
            std::string requestMethod = ets.size() <= numEtsGetLimit ? "GET" : "POST";
            json out = spiceAPIQuery("getTargetOrientations", args, requestMethod);
            vector<vector<double>> kvect = json2DFloatArrayTo2DVector(out["body"]["return"]);
            return make_pair(kvect, out["body"]["kernels"]);
        }

        if (ets.size() < 1) {
            throw invalid_argument("No ephemeris times given.");
        }

        json ephemKernels = {};

        if (mission.empty()) mission = inferMission({}, {toFrame, refFrame});

        if (searchKernels) {
            vector<string> searchMissions = {mission, "base"};
            // refFrame may resolve to a different mission (e.g. 31001=MOON_ME → "moon")
            // whose FK kernels aren't stored under the primary mission's DB key.
            if (!mission.empty()) {
                string refMission = inferMission({}, {refFrame});
                if (!refMission.empty() && refMission != mission) {
                    searchMissions.insert(searchMissions.begin() + 1, refMission);
                }
            }
            ephemKernels = Inventory::search_for_kernelsets(searchMissions, {"sclk", "ck", "pck", "fk", "ik", "iak", "lsk", "tspk"}, ets.front(), ets.back(), ckQualities, {"noquality"}, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(ephemKernels, regexk);
        }

        auto start = std::chrono::high_resolution_clock::now();
        KernelSet ephemSet(ephemKernels);
        auto stop = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::microseconds>(stop - start);
        SPDLOG_TRACE("Time in std::chrono::microseconds to furnish kernel sets: {}", duration.count());

        start = std::chrono::high_resolution_clock::now();
        vector<vector<double>> orientations = {};
        vector<double> orientation;
        for (auto et: ets) {
            orientation = getTargetOrientation(et, toFrame, refFrame);
            orientations.push_back(orientation);
        }
        stop = std::chrono::high_resolution_clock::now();
        duration = std::chrono::duration_cast<std::chrono::microseconds>(stop - start);
        SPDLOG_TRACE("Time in std::chrono::microseconds to get data results: {}", duration.count());
    
        return {orientations, ephemKernels};
    }

    pair<vector<vector<double>>, json> getTargetOrientationsRanged(double startEt, 
                                                                   double stopEt, 
                                                                   int numRecords, 
                                                                   int toFrame, 
                                                                   int refFrame, 
                                                                   string mission, 
                                                                   vector<string> ckQualities, 
                                                                   bool useWeb, 
                                                                   bool searchKernels, 
                                                                   bool fullKernelPath, 
                                                                   int limitCk, 
                                                                   int limitSpk, 
                                                                   vector<string> kernelList) 
    {
        SPDLOG_TRACE("Calling getTargetOrientationsRanged with {}, {}, {}, {}, {}, {}, {}, {}, {}, {}", startEt, 
                                                                                                        stopEt, 
                                                                                                        numRecords, 
                                                                                                        toFrame, 
                                                                                                        refFrame, 
                                                                                                        mission, 
                                                                                                        ckQualities.size(), 
                                                                                                        useWeb, 
                                                                                                        searchKernels, 
                                                                                                        kernelList.size());

        if (useWeb) {
            // @TODO validity checks
            json args = json::object({
                {"startEt", startEt},
                {"stopEt", stopEt},
                {"numRecords", numRecords},
                {"toFrame", toFrame},
                {"refFrame", refFrame},
                {"mission", mission},
                {"ckQualities", ckQualities},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            // @TODO check that json exists / contains what we're looking for
            json out = spiceAPIQuery("getTargetOrientationsRanged", args);
            vector<vector<double>> kvect = json2DFloatArrayTo2DVector(out["body"]["return"]);
            return make_pair(kvect, out["body"]["kernels"]);
        }

        double etInterval = 0;
        if (numRecords < 1) {
            throw invalid_argument("Number of Ephemeris Time Records was less than 1."); 
        }
        else if (numRecords > 1) {
            etInterval = (stopEt - startEt) / ((double)numRecords - 1);
        }

        auto start = std::chrono::high_resolution_clock::now();

        vector<double> ets(numRecords, 0.0);
        for (int i = 0; i < numRecords; i++) {
            ets[i] = startEt + i*etInterval;
        }

        pair<vector<vector<double>>, json> results = getTargetOrientations(ets, 
                                                                           toFrame, 
                                                                           refFrame, 
                                                                           mission, 
                                                                           ckQualities, 
                                                                           false, 
                                                                           searchKernels, 
                                                                           fullKernelPath, 
                                                                           limitCk, 
                                                                           limitSpk, 
                                                                           kernelList);

        auto stop = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::microseconds>(stop - start);
        SPDLOG_TRACE("Time in std::chrono::microseconds to get data results: {}", duration.count());

        return results;
    }

    pair<vector<vector<double>>, json> getExactTargetOrientations(double startEt, double stopEt, int toFrame, int refFrame, int exactCkFrame, string mission, vector<string> ckQualities, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        SPDLOG_TRACE("Calling getExactTargetOrientations with startEt={}, stopEt={}, toFrame={}, refFrame={}, exactCkFrame={}, mission={}, ckQualities.size()={}, useWeb={}, searchKernels={}, kernelList.size()={}", 
            startEt, stopEt, toFrame, refFrame, exactCkFrame, mission, ckQualities.size(), useWeb, searchKernels, kernelList.size());
        
        if (useWeb){
            json args = json::object({
                {"startEt", startEt},
                {"stopEt", stopEt},
                {"toFrame", toFrame},
                {"refFrame", refFrame},
                {"exactCkFrame", exactCkFrame},
                {"mission", mission},
                {"ckQualities", ckQualities},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("getExactTargetOrientations", args);
            vector<vector<double>> kvect = json2DFloatArrayTo2DVector(out["body"]["return"]);
            return make_pair(kvect, out["body"]["kernels"]);
        }
        
        // force searchKernels and useWeb to false
        auto [exactCkTimes, kernels1] = extractExactCkTimes(startEt, stopEt, exactCkFrame, mission, ckQualities, false, searchKernels, fullKernelPath, 1, 1, kernelList);
        SPDLOG_DEBUG("Number of exact ck times = {}", exactCkTimes.size());
        auto [orientations, kernels2] = getTargetOrientations(exactCkTimes, toFrame, refFrame, mission, ckQualities, false, searchKernels, fullKernelPath, limitCk, limitSpk, kernelList);
        json ephemKernels = merge_json(kernels1, kernels2);

        // Merge the two vectors into a new vector of format t,x,y,z,w
        vector<vector<double>> ephems;
        size_t n = std::min(exactCkTimes.size(), orientations.size());
        
        SPDLOG_DEBUG("n = {}", n);
        for (size_t i = 0; i < n; ++i) {
            if (orientations[i].size() == 4) {
                vector<double> merged = {exactCkTimes[i], orientations[i][0], orientations[i][1], orientations[i][2], orientations[i][3]};
                ephems.push_back(merged);
            }
            else if (orientations[i].size() > 4) {
                vector<double> merged = {exactCkTimes[i], 
                                         orientations[i][0], orientations[i][1], orientations[i][2], orientations[i][3],
                                         orientations[i][4], orientations[i][5], orientations[i][6]};
                ephems.push_back(merged);
            }
        }

        return {ephems, ephemKernels};
    }


    pair<double, json> strSclkToEt(int frameCode, string sclk, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        SPDLOG_TRACE("calling strSclkToEt({}, {}, {}, {}, {}, {})", frameCode, sclk, mission, useWeb, searchKernels, kernelList.size());

        if (useWeb) {
            json args = json::object({
                {"frameCode", frameCode},
                {"sclk", sclk},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("strSclkToEt", args);
            double result = out["body"]["return"].get<double>();
            return make_pair(result, out["body"]["kernels"]);
        }

        json ephemKernels;
        if (mission.empty()) mission = inferMission({}, {frameCode});

        if (searchKernels) {
            ephemKernels = Inventory::search_for_kernelsets({"base", mission}, {"lsk", "fk", "sclk"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(ephemKernels, regexk);
        }

        KernelSet kSet(ephemKernels);
        
        SpiceDouble et;
        checkNaifErrors();
        try {
            scs2e_c(frameCode, sclk.c_str(), &et);
            checkNaifErrors();
            SPDLOG_DEBUG("strsclktoet({}, {}, {}) -> {}", frameCode, mission, sclk, et);
        }
        catch(exception &e) { 
            // we want the platforms code, if they passs in an instrument code (e.g. -85600), truncate it to (-85)
            frameCode = (abs(frameCode / 1000) > 0) ? frameCode/1000 : frameCode;
            scs2e_c(frameCode, sclk.c_str(), &et);
            checkNaifErrors();
            SPDLOG_DEBUG("strsclktoet({}, {}, {}) -> {}", frameCode, mission, sclk, et); 
        }
        return {et, ephemKernels};
    }


    pair<string, json> doubleEtToSclk(int frameCode, double et, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        SPDLOG_TRACE("calling doubleEtToSclk({}, {}, {}, {}, {}, {})", frameCode, et, mission, useWeb, searchKernels, kernelList.size());

        json ephemKernels;

        if (useWeb) {
            json args = json::object({
                {"frameCode", frameCode},
                {"et", et},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("doubleEtToSclk", args);
            string result = out["body"]["return"].get<string>();
            return make_pair(result, out["body"]["kernels"]);
        }

        if (mission.empty()) mission = inferMission({}, {frameCode});

        if (searchKernels) {
          ephemKernels = Inventory::search_for_kernelsets({"base", mission}, {"fk", "lsk", "sclk"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(ephemKernels, regexk);
        }

        KernelSet sclkSet(ephemKernels);

        SpiceChar sclk[100];
        checkNaifErrors();
        sce2s_c(frameCode, et, 100, sclk);
        checkNaifErrors();
        SPDLOG_DEBUG("strsclktoet({}, {}, {}) -> {}", frameCode, mission, sclk, et);

        return make_pair(string(sclk), ephemKernels);
    }


    pair<double, json> doubleSclkToEt(int frameCode, double sclk, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {

        if (useWeb){
            json args = json::object({
                {"frameCode", frameCode},
                {"sclk", sclk},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("doubleSclkToEt", args);
            double result = out["body"]["return"].get<double>();
            return make_pair(result, out["body"]["kernels"]);
        }
        
        json sclks;

        if (mission.empty()) mission = inferMission({}, {frameCode});

        if (searchKernels) {
            sclks = Inventory::search_for_kernelsets({"base", mission}, {"lsk", "fk", "sclk"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(sclks, regexk);
        }

        KernelSet sclkSet(sclks);
        
        // we want the platforms code, if they passs in an instrument code (e.g. -85600), truncate it to (-85)
        frameCode = (abs(frameCode / 1000) > 0) ? frameCode/1000 : frameCode; 

        SpiceDouble et;
        checkNaifErrors();
        sct2e_c(frameCode, sclk, &et);
        checkNaifErrors();
        SPDLOG_DEBUG("strsclktoet({}, {}, {}) -> {}", frameCode, mission, sclk, et);

        return {et, sclks};
    }


    pair<double, json> utcToEt(string utc, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {

        if (useWeb){
            json args = json::object({
                {"utc", utc},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("utcToEt", args);
            double result = out["body"]["return"].get<double>();
            return make_pair(result, out["body"]["kernels"]);
        }

        json lsks = {};

        // get lsk kernel
        if (searchKernels) {
            lsks = Inventory::search_for_kernelset("base", {"lsk"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(lsks, regexk);
        }

        double et;

        // Use LSK kernel if available, otherwise fall back to utcet
        if(searchKernels || !kernelList.empty()) {
            SPDLOG_TRACE("Using LSK kernel for UTC to ET conversion");
            KernelSet lsk(lsks);
            checkNaifErrors();
            str2et_c(utc.c_str(), &et);
            checkNaifErrors();
        } else {
            SPDLOG_TRACE("No kernels provided, using utcet for UTC to ET conversion");
            et = calendarTimeToEphemTime(utc);
        }

        return {et, lsks};
    }


    pair<string, json> etToUtc(double et, string format, double precision, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {

        if (useWeb){
            json args = json::object({
                {"et", et},
                {"format", format},
                {"precision", precision},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("etToUtc", args);
            string result = out["body"]["return"].get<string>();
            return make_pair(result, out["body"]["kernels"]);
        }

        json lsks = {};

        // get lsk kernel
        if (searchKernels) {
            lsks = Inventory::search_for_kernelset("base", {"lsk"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }
        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(lsks, regexk);
        }

        string utc_string;

        // Use LSK kernel if available, otherwise fall back to utcet
        if(searchKernels || !kernelList.empty()) {
            SPDLOG_TRACE("Using LSK kernel for ET to UTC conversion");
            KernelSet lsk(lsks);
            SpiceChar utc_spice[100];
            checkNaifErrors();
            et2utc_c(et, format.c_str(), precision, 100, utc_spice);
            checkNaifErrors();
            utc_string = string(utc_spice);
        } else {
            SPDLOG_TRACE("No kernels provided, using utcet for ET to UTC conversion");
            // Note: format and precision parameters are used with utcet
            // utcet always returns ISO 8601 format with Z suffix
            int prec = static_cast<int>(precision);
            int utclen = 19 + prec + 3;  // Fixed format size
            utc_string = ephemTimeToCalendarTime(et, format, prec, utclen);
        }

        return {utc_string, lsks};
    }


    pair<vector<double>, json> doubleEtsToSclkTicks(int frameCode, vector<double> ets, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        SPDLOG_TRACE("calling doubleEtsToSclkTicks({}, {} ets, {}, {}, {}, {})", frameCode, ets.size(), mission, useWeb, searchKernels, kernelList.size());

        json ephemKernels;

        if (useWeb) {
            json args = json::object({
                {"frameCode", frameCode},
                {"ets", ets},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("doubleEtsToSclkTicks", args);
            vector<double> result = out["body"]["return"].get<vector<double>>();
            return make_pair(result, out["body"]["kernels"]);
        }

        if (mission.empty()) mission = inferMission({}, {frameCode});

        if (searchKernels) {
            ephemKernels = Inventory::search_for_kernelsets({"base", mission}, {"fk", "lsk", "sclk"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(ephemKernels, regexk);
        }

        KernelSet sclkSet(ephemKernels);

        vector<double> ticks;
        ticks.reserve(ets.size());
        for (double et : ets) {
            double tick;
            checkNaifErrors();
            sce2c_c(frameCode, et, &tick);
            checkNaifErrors();
            ticks.push_back(tick);
        }
        SPDLOG_DEBUG("doubleEtsToSclkTicks({}, {}) -> {} ticks", frameCode, mission, ticks.size());

        return make_pair(ticks, ephemKernels);
    }


    pair<int, json> translateNameToCode(string frame, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {    
        
        if (useWeb){
            json args = json::object({
                {"frame", frame},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("translateNameToCode", args);
            int result = out["body"]["return"].get<int>();
            return make_pair(result, out["body"]["kernels"]);
        }
        
        SpiceInt code;
        SpiceBoolean found;
        json kernelsToLoad = {};

        if (mission.empty()) mission = inferMission({frame}, {});

        if (mission != "" && searchKernels) {
            kernelsToLoad = Inventory::search_for_kernelset(mission, {"fk", "ik", "iak"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(kernelsToLoad, regexk);
        }

        KernelSet kset(kernelsToLoad);

        checkNaifErrors();
        bodn2c_c(frame.c_str(), &code, &found);
        checkNaifErrors();

        if (!found) {
            namfrm_c(frame.c_str(), &code);
            checkNaifErrors();
        }

        if (code == 0) {
            throw invalid_argument(fmt::format("Frame code for frame name [{}] not found.", frame));
        }

        return {code, kernelsToLoad};
    }


    pair<string, json> translateCodeToName(int frame, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        
        if (useWeb){
            json args = json::object({
                {"frame", frame},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("translateCodeToName", args);
            string result = out["body"]["return"].get<string>();
            return make_pair(result, out["body"]["kernels"]);
        }

        SpiceChar name[128];
        SpiceBoolean found;
        json kernelsToLoad = {};

        if (mission.empty()) mission = inferMission({}, {frame});

        if (mission != "" && searchKernels){
            kernelsToLoad = Inventory::search_for_kernelset(mission, {"fk", "ik", "iak"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }
        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(kernelsToLoad, regexk);
        }

        KernelSet kset(kernelsToLoad);

        checkNaifErrors();
        bodc2n_c(frame, 128, name, &found);
        checkNaifErrors();

        if(!found) {  
            frmnam_c(frame, 128, name);
            checkNaifErrors();
        }

        if(strlen(name) == 0) {
            throw invalid_argument(fmt::format("Frame name for code {} not found.", frame));
        }

        return {string(name), kernelsToLoad};
    }


    pair<vector<int>, json> getFrameInfo(int frame, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        
        if (useWeb){
            json args = json::object({
                {"frame", frame},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("getFrameInfo", args);
            vector<int> result = jsonIntArrayToVector(out["body"]["return"]);
            return make_pair(result, out["body"]["kernels"]);
        }

        SpiceInt cent;
        SpiceInt frclss;
        SpiceInt clssid;
        SpiceBoolean found;

        json kernelsToLoad = {};

        if (mission.empty()) mission = inferMission({}, {frame});

        if (mission != "" && searchKernels) {
            // Load only the FKs
            kernelsToLoad = Inventory::search_for_kernelset(mission, {"fk"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }
        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(kernelsToLoad, regexk);
        }
        KernelSet kset(kernelsToLoad);

        checkNaifErrors();
        frinfo_c(frame, &cent, &frclss, &clssid, &found);
        checkNaifErrors();
        SPDLOG_TRACE("RETURN FROM FRINFO: {}, {}, {}, {}", cent, frclss, clssid, found);

        if (!found) {
            throw invalid_argument(fmt::format("Frame info for code {} not found.", frame));
        }

        return {{cent, frclss, clssid}, kernelsToLoad};
    }


    pair<json, json> getTargetFrameInfo(int targetId, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        
        if (useWeb){
            json args = json::object({
                {"targetId", targetId},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("getTargetFrameInfo", args);
            json result = out["body"]["return"];
            return make_pair(result, out["body"]["kernels"]);
        }

        SpiceInt frameCode;
        SpiceChar frameName[128];
        SpiceBoolean found;

        json frameInfo;
        json kernelsToLoad = {};

        if (mission.empty()) mission = inferMission({}, {targetId});

        if (mission != "" && searchKernels) {
            kernelsToLoad = Inventory::search_for_kernelsets({mission, "base"}, {"fk"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(kernelsToLoad, regexk);
        }

        KernelSet kSet(kernelsToLoad);

        checkNaifErrors();
        cidfrm_c(targetId, 128, &frameCode, frameName, &found);
        checkNaifErrors();

        if(!found) {  
            throw invalid_argument(fmt::format("Frame info for target id {} not found.", targetId));
        }

        frameInfo["frameCode"] = frameCode;
        frameInfo["frameName"] = frameName;

        return {frameInfo, kernelsToLoad};
    }


    pair<json, json> findMissionKeywords(string key, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        
        if (useWeb){
            json args = json::object({
                {"key", key},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("findMissionKeywords", args);
            json result = out["body"]["return"];
            return make_pair(result, out["body"]["kernels"]);
        }

        json translationKernels = {};

        if (mission != "" && searchKernels) {
            translationKernels = Inventory::search_for_kernelset(mission, {"iak", "fk", "ik", "iak"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(translationKernels, regexk);
        }

        KernelSet kset(translationKernels);

        return {findKeywords(key), translationKernels};
    }


    pair<json, json> findTargetKeywords(string key, string mission, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        
        if (useWeb){
            json args = json::object({
                {"key", key},
                {"mission", mission},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("findTargetKeywords", args);
            json result = out["body"]["return"];
            return make_pair(result, out["body"]["kernels"]);
        }
        
        json kernelsToLoad = {};

        if (mission != "" && searchKernels) {
            kernelsToLoad = Inventory::search_for_kernelsets({mission, "base"}, {"pck"}, default_StartTime, default_StopTime, default_KernelQualities, default_KernelQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(kernelsToLoad, regexk);
        }

        KernelSet kSet(kernelsToLoad);
        return {findKeywords(key), kernelsToLoad};
    }


    pair<vector<vector<int>>, json> frameTrace(double et, int initialFrame, string mission, vector<string> ckQualities, vector<string> spkQualities, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        checkNaifErrors();

        if (useWeb){
            json args = json::object({
                {"et", et},
                {"initialFrame", initialFrame},
                {"mission", mission},
                {"ckQualities", ckQualities},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("frameTrace", args);
            vector<vector<int>> kvect = json2DIntArrayTo2DVector(out["body"]["return"], true);
            return make_pair(kvect, out["body"]["kernels"]);
        }

        json ephemKernels;

        if (mission.empty()) mission = inferMission({}, {initialFrame});

        if (searchKernels) {
            ephemKernels = Inventory::search_for_kernelsets({mission, "base"}, {"sclk", "ck", "pck", "fk", "ik", "iak", "lsk", "spk", "tspk"}, et, et, ckQualities, spkQualities, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(ephemKernels, regexk);
        }
        KernelSet ephemSet(ephemKernels);

        checkNaifErrors();
        // The code for this method was extracted from the Naif routine rotget written by N.J. Bachman &
        //   W.L. Taber (JPL)
        int           center;
        int           type;
        int           typid;
        SpiceBoolean  found;
        int           frmidx;  // Frame chain index for current frame
        SpiceInt      nextFrame;   // Naif frame code of next frame
        int           J2000Code = 1;
        checkNaifErrors();
        vector<int> frameCodes;
        vector<int> frameTypes;
        vector<int> constantFrames;
        vector<int> timeFrames;
        frameCodes.push_back(initialFrame);
        frinfo_c((SpiceInt)frameCodes[0],
                    (SpiceInt *)&center,
                    (SpiceInt *)&type,
                    (SpiceInt *)&typid, &found);
        frameTypes.push_back(type);

        while (frameCodes[frameCodes.size() - 1] != J2000Code) {
            frmidx  =  frameCodes.size() - 1;
            // First get the frame type  (Note:: we may also need to save center if we use dynamic frames)
            // (Another note:  the type returned is the Naif from type.  This is not quite the same as the
            // SpiceRotation enumerated FrameType.  The SpiceRotation FrameType differentiates between
            // pck types.  FrameTypes of 2, 6, and 7 will all be considered to be Naif frame type 2.  The
            // logic for FrameTypes in this method is correct for all types except type 7.  Current pck
            // do not exercise this option.  Should we ever use pck with a target body not referenced to
            // the J2000 frame and epoch, both this method and loadPCFromSpice will need to be modified.
            frinfo_c((SpiceInt) frameCodes[frmidx],
                    (SpiceInt *) &center,
                    (SpiceInt *) &type,
                    (SpiceInt *) &typid, &found);

            if (!found) {
            string msg = "The frame " + to_string(frameCodes[frmidx]) + " is not supported by Naif";
            throw logic_error(msg);
            }

            double matrix[3][3];

            // To get the next link in the frame chain, use the frame type
            // 1 = INTERNAL, 2 = PCK, 6 = SWITCH
            // A switch frame links directly to J2000: its base frame depends on
            // the time and on which kernels cover it, and CSPICE resolves that
            // when the rotation is computed.
            if (type == 1 ||  type == 2 || type == 6) {
            nextFrame = J2000Code;
            }
            // 3 = CK
            else if (type == 3) {
            ckfrot_((SpiceInt *) &typid, &et, (double *) matrix, &nextFrame, (logical *) &found);

            if (!found) {
                string msg = "The ck rotation from frame " + to_string(frameCodes[frmidx]) + " can not "
                    + "be found due to no pointing available at requested time or a problem with the "
                    + "frame";
                throw logic_error(msg);
            }
            }
            // 4 = TK
            else if (type == 4) {
            tkfram_((SpiceInt *) &typid, (double *) matrix, &nextFrame, (logical *) &found);
            if (!found) {
                string msg = "The tk rotation from frame " + to_string(frameCodes[frmidx]) +
                            " can not be found";
                throw logic_error(msg);
            }
            }
            // 5 = DYN
            else if (type == 5) {
            //
            //        Unlike the other frame classes, the dynamic frame evaluation
            //        routine ZZDYNROT requires the input frame ID rather than the
            //        dynamic frame class ID. ZZDYNROT also requires the center ID
            //        we found via the FRINFO call.

            zzdynrot_((SpiceInt *) &typid, (SpiceInt *) &center, &et, (double *) matrix, &nextFrame);
            }

            else {
            string msg = "The frame " + to_string(frameCodes[frmidx]) +
                            " has a type " + to_string(type) + " not supported by your version of Naif Spicelib. " + 
                            "You need to update.";
            throw logic_error(msg);
            }
            frameCodes.push_back(nextFrame);
            frameTypes.push_back(type);
        }
        SPDLOG_TRACE("All Frame Chain Codes: {}", fmt::join(frameCodes, ", "));

        constantFrames.clear();
        // 4 = TK
        while (frameCodes.size() > 0) {
            if (frameTypes[0] == 4) {
            constantFrames.push_back(frameCodes[0]);
            frameCodes.erase(frameCodes.begin());
            frameTypes.erase(frameTypes.begin());
            }
            else {
            break;
            }
        }

        if (constantFrames.size() != 0) {
            timeFrames.push_back(constantFrames[constantFrames.size() - 1]);
        }

        for (int i = 0;  i < (int) frameCodes.size(); i++) {
            timeFrames.push_back(frameCodes[i]);
        }
        SPDLOG_TRACE("Time Dependent Frame Chain Codes: {}", fmt::join(timeFrames, ", "));
        SPDLOG_TRACE("Constant Frame Chain Codes: {}", fmt::join(constantFrames, ", "));
        checkNaifErrors();

        vector<vector<int>> res = {timeFrames, constantFrames};
        return {res, ephemKernels};
    }


    pair<vector<double>, json> extractExactCkTimes(double observStart, double observEnd, int targetFrame, string mission, vector<string> ckQualities, bool useWeb, bool searchKernels, bool fullKernelPath, int limitCk, int limitSpk, vector<string> kernelList) {
        SPDLOG_TRACE("Calling extractExactCkTimes with {}, {}, {}, {}, {}, {}, {}", observStart, observEnd, targetFrame, mission, ckQualities.size(), useWeb, searchKernels);
        
        if (useWeb){
            json args = json::object({
                {"observStart", observStart},
                {"observEnd", observEnd},
                {"targetFrame",targetFrame},
                {"mission", mission},
                {"ckQualities", ckQualities},
                {"searchKernels", searchKernels},
                {"fullKernelPath", fullKernelPath},
                {"limitCk", limitCk},
                {"limitSpk", limitSpk},
                {"kernelList", kernelList}
            });
            json out = spiceAPIQuery("extractExactCkTimes", args);
            vector<double> kvect = jsonDoubleArrayToVector(out["body"]["return"]);
            return make_pair(kvect, out["body"]["kernels"]);
        }

        json missionJson;
        json ephemKernels = {};

        if (mission.empty()) mission = inferMission({}, {targetFrame});

        if (searchKernels) {
            ephemKernels = Inventory::search_for_kernelsets({mission, "base"}, {"ck", "sclk", "lsk"}, observStart, observEnd, ckQualities, {"noquality"}, fullKernelPath, limitCk, limitSpk);
        }

        if (!kernelList.empty()) {
            json regexk = Inventory::search_for_kernelset_from_regex(kernelList, fullKernelPath);
            // merge them into the ephem kernels overwriting anything found in the query
            merge_json(ephemKernels, regexk);
        }

        KernelSet ephemSet(ephemKernels);

        int count = 0;

        //  Next line added 12-03-2009 to allow observations to cross segment boundaries
        double currentTime = observStart;
        bool timeLoaded = false;

        // Get number of ck loaded for this rotation.  This method assumes only one SpiceRotation
        // object is loaded.
        checkNaifErrors();
        ktotal_c("ck", (SpiceInt *)&count);

        SPDLOG_DEBUG("CK count = {}", count);
        if (count > 1) {
            std::string msg = "Unable to get exact CK record times when more than 1 CK is loaded, Aborting";
            throw std::runtime_error(msg);
        }
        else if (count < 1) {
            std::string msg = "No CK kernels loaded, Aborting";
            throw std::runtime_error(msg);
        }

        // case of a single ck -- read instances and data straight from kernel for given time range
        SpiceInt handle;

        // Define some Naif constants
        const int FILESIZ = 128;
        const int TYPESIZ = 32;
        const int SOURCESIZ = 128;
        //      double DIRSIZ = 100;

        SpiceChar file[FILESIZ];
        SpiceChar filtyp[TYPESIZ]; // kernel type (ck, ek, etc.)
        SpiceChar source[SOURCESIZ];

        SpiceBoolean found;
        bool observationSpansToNextSegment = false;

        double segStartEt;
        double segStopEt;

        kdata_c(0, "ck", FILESIZ, TYPESIZ, SOURCESIZ, file, filtyp, source, &handle, &found);
        dafbfs_c(handle);
        daffna_c(&found);
        int spCode = ((int)(targetFrame / 1000)) * 1000;
        std::vector<double> cacheTimes = {};

        while (found) {
            observationSpansToNextSegment = false;
            double sum[10]; // daf segment summary
            double dc[2];   // segment starting and ending times in tics
            SpiceInt ic[6]; // segment summary values:
            // instrument code for platform,
            // reference frame code,
            // data type,
            // velocity flag,
            // offset to quat 1,
            // offset to end.
            dafgs_c(sum);
            dafus_c(sum, (SpiceInt)2, (SpiceInt)6, dc, ic);

            // Don't read type 5 ck here
            if (ic[2] == 5)
                break;

            // Check times for type 3 ck segment if spacecraft matches
            if (ic[0] == spCode && ic[2] == 3) {
                sct2e_c((int)spCode / 1000, dc[0], &segStartEt);
                sct2e_c((int)spCode / 1000, dc[1], &segStopEt);
                checkNaifErrors();
                double et;

                // Get times for this segment
                if (currentTime >= segStartEt && currentTime <= segStopEt) {

                    // Check for a gap in the time coverage by making sure the time span of the observation
                    //  does not cross a segment unless the next segment starts where the current one ends
                    if (observationSpansToNextSegment && currentTime > segStartEt) {
                        std::string msg = "Observation crosses segment boundary--unable to interpolate pointing";
                        throw std::runtime_error(msg);
                    }
                    if (observEnd > segStopEt) {
                        observationSpansToNextSegment = true;
                    }

                    // Extract necessary header parameters
                    int dovelocity = ic[3];
                    int end = ic[5];
                    double val[2];
                    dafgda_c(handle, end - 1, end, val);
                    //            int nints = (int) val[0];
                    int ninstances = (int)val[1];
                    int numvel = dovelocity * 3;
                    int quatnoff = ic[4] + (4 + numvel) * ninstances - 1;
                    //            int nrdir = (int) (( ninstances - 1 ) / DIRSIZ); /* sclkdp directory records */
                    int sclkdp1off = quatnoff + 1;
                    int sclkdpnoff = sclkdp1off + ninstances - 1;
                    //            int start1off = sclkdpnoff + nrdir + 1;
                    //            int startnoff = start1off + nints - 1;
                    int sclkSpCode = spCode / 1000;

                    // Now get the times
                    std::vector<double> sclkdp(ninstances);
                    dafgda_c(handle, sclkdp1off, sclkdpnoff, (SpiceDouble *)&sclkdp[0]);

                    int instance = 0;
                    sct2e_c(sclkSpCode, sclkdp[0], &et);

                    while (instance < (ninstances - 1) && et < currentTime) {
                        instance++;
                        sct2e_c(sclkSpCode, sclkdp[instance], &et);
                    }

                    if (instance > 0)
                        instance--;
                    sct2e_c(sclkSpCode, sclkdp[instance], &et);

                    while (instance < (ninstances - 1) && et < observEnd) {
                        cacheTimes.push_back(et);
                        instance++;
                        sct2e_c(sclkSpCode, sclkdp[instance], &et);
                    }
                    cacheTimes.push_back(et);

                    if (!observationSpansToNextSegment) {
                        timeLoaded = true;
                        break;
                    }
                    else {
                        currentTime = segStopEt;
                    }
                }
            }
            dafcs_c(handle);  // Continue search in daf last searched
            daffna_c(&found); // Find next forward array in current daf
        }

        return {cacheTimes, ephemKernels};
    }

    std::pair<string, nlohmann::json> searchForKernelsets(vector<string> spiceqlNames, 
                                                          vector<string> types, 
                                                          double startTime, 
                                                          double stopTime,
                                                          vector<string> ckQualities, 
                                                          vector<string> spkQualities, 
                                                          bool useWeb, 
                                                          bool fullKernelPath, 
                                                          int limitCk, 
                                                          int limitSpk,
                                                          bool overwrite,
                                                          bool getIntervals) {
      QueryOpts options;
      options.useWeb = useWeb;
      options.fullKernelPath = fullKernelPath;
      options.limitCk = limitCk;
      options.limitSpk = limitSpk;
      return searchForKernelsets(spiceqlNames, types, startTime, stopTime, ckQualities, spkQualities, options, overwrite, getIntervals);
  }


    std::pair<string, nlohmann::json> searchForKernelsets(vector<string> spiceqlNames, 
                                                          vector<string> types, 
                                                          double startTime, 
                                                          double stopTime,
                                                          vector<string> ckQualities, 
                                                          vector<string> spkQualities, 
                                                          QueryOpts options,
                                                          bool overwrite,
                                                          bool getIntervals) {
    SPDLOG_TRACE("Calling searchForKernelsets with {}, {}, {}, {}, {}, {}, {}", spiceqlNames, types, startTime, stopTime, ckQualities.size(), spkQualities.size(), options.useWeb);
    
      if (options.useWeb){
        json args = json::object({
            {"spiceqlNames", spiceqlNames},
            {"types", types},
            {"startTime", startTime},
            {"stopTime", stopTime},
            {"ckQualities", ckQualities},
            {"spkQualities", spkQualities},
            {"fullKernelPath", options.fullKernelPath},
            {"limitCk", options.limitCk},
            {"limitSpk", options.limitSpk},
            {"overwrite", overwrite},
            {"getIntervals", getIntervals},
            {"priorityPck", options.priorityPck}
        });
        json out = spiceAPIQuery("searchForKernelsets", args);
        string kvect = out["body"]["return"];
        return make_pair(kvect, out["body"]["kernels"]);
      }
      json kernels = Inventory::search_for_kernelsets(spiceqlNames, types, startTime, stopTime, ckQualities, spkQualities, options.fullKernelPath, options.limitCk, options.limitSpk, overwrite, getIntervals, options.priorityPck);
      return {"", kernels};
  }


  pair<json, json> getKernelIntervals(vector<string> kernels, bool useWeb) {
    SPDLOG_TRACE("Calling getKernelIntervals with {}, {}", kernels, useWeb);

      if (useWeb){
        json args = json::object({
            {"kernels", kernels}
        });
        json out = spiceAPIQuery("getKernelIntervals", args);
        json result = out["body"]["return"];
        return make_pair(result, out["body"]["kernels"]);
      }
      json intervals = Inventory::get_kernel_intervals(kernels);
      return {intervals, json::object()};
  }
}
