// mergeJSONs.cpp
#include <iostream>
#include <fstream>
#include <algorithm>
#include <filesystem>
#include <map>
#include <array>
#include <string>
#include <vector>
#include <unordered_set>
#include <cmath>
#include <cctype>
#include <set>
#include <nlohmann/json.hpp>
#include "SampleTool.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

/*
 * Merge flattened JSONs that use the 3-element totals layout:
 * [ count, sumW, err = sqrt(sumW2) ]
 *
 * Internally store index 2 = sumW2 (variance) while merging. Correlated
 * dataset lineages combine errors linearly in the final reduction.
 */

bool mergeJSONsFlattenedWithFileBreakdown(
    SampleTool& ST,
    const std::vector<std::string> &inputFiles,
    const std::string &outMergedFile,
    const std::string &outFilesFile = "",
    const std::vector<std::string> &preferredGroups = {}
)
{
    // Recursive expansion of a group into concrete entries (avoid cycles)
    std::function<void(const std::string&, std::unordered_set<std::string>&, std::unordered_set<std::string>&)> expandGroupRec;
    expandGroupRec = [&ST, &expandGroupRec](const std::string &group,
                                           std::unordered_set<std::string> &out,
                                           std::unordered_set<std::string> &visited) -> void {
        if (visited.find(group) != visited.end()) return; // avoid cycles
        visited.insert(group);

        auto it = ST.MasterDict.find(group);
        if (it == ST.MasterDict.end()) return;

        for (const auto &[entry, factor] : it->second) {
            // If the entry is itself a group key, recurse; otherwise treat it as a file path
            if (ST.MasterDict.find(entry) != ST.MasterDict.end()) {
                expandGroupRec(entry, out, visited);
            } else {
                out.insert(entry);
            }
        }
    };

    // Cache expanded entries per group to avoid repeated recursion
    std::unordered_map<std::string, std::vector<std::string>> expandedCache;
    auto getExpandedEntries = [&expandedCache, &expandGroupRec](const std::string &group) -> const std::vector<std::string>& {
        auto cit = expandedCache.find(group);
        if (cit != expandedCache.end()) return cit->second;

        std::unordered_set<std::string> expandedSet;
        std::unordered_set<std::string> visited;
        expandGroupRec(group, expandedSet, visited);

        std::vector<std::string> vec;
        vec.reserve(expandedSet.size());
        for (const auto &s : expandedSet) vec.push_back(s);

        // cache and return
        auto ret = expandedCache.emplace(group, std::move(vec));
        return ret.first->second;
    };

    auto fileStem = [](const std::string &path) {
        return fs::path(path).stem().string();  // removes .root
    };

    auto resolveGroup = [&ST, &preferredGroups, &getExpandedEntries, &fileStem]
                        (const std::string &jsonKey) -> std::string {
        const std::string keyBase = fs::path(jsonKey).filename().string();
    
        // --- 0) Always check data_obs first ---
        if (ST.MasterDict.find("data_obs") != ST.MasterDict.end()) {
            for (const auto &entry : getExpandedEntries("data_obs")) {
                if (keyBase == fileStem(entry)) return "data_obs";
            }
        }
    
        // --- 1) Preferred groups from YAML ---
        for (const auto &pref : preferredGroups) {
            if (pref == "data_obs") continue; // already handled
            for (const auto &entry : getExpandedEntries(pref)) {
                if (keyBase == fileStem(entry)) {
                    return pref;
                }
            }
        }
    
        // --- 2) Fallback: all groups ---
        for (const auto &kv : ST.MasterDict) {
            const std::string &group = kv.first;
            if (group == "data_obs") continue; // already handled
            for (const auto &entry : getExpandedEntries(group)) {
                if (keyBase == fileStem(entry)) {
                    return group;
                }
            }
        }
    
        // --- 3) If nothing matched, just return the original key ---
        return jsonKey;
    };

    // Types for clarity:
    using Triple = std::array<double,3>; // [count, sumW, sumW2]

    auto correlatedDatasetKey = [](const std::string &filePath) -> std::string {
        const fs::path path(filePath);
        const std::string directory = path.parent_path().filename().string();
        std::string filename = path.filename().string();

        if (directory == "Summer24_130X" || directory == "Summer25_130X" || directory == "Summer26_130X") {
            // Retain handling for legacy combined-campaign filenames
            for (const char *era : {"Summer25", "Summer26"}) {
                const std::string legacySuffix =
                    std::string("_Summer24_") + era + "_130X.root";
                if (filename.size() >= legacySuffix.size() &&
                    filename.compare(filename.size() - legacySuffix.size(),
                                    legacySuffix.size(), legacySuffix) == 0) {
                    filename.replace(filename.size() - legacySuffix.size(),
                                    legacySuffix.size(), "_Summer24_130X.root");
                    break;
                }
            }
            // Treat plain Summer25 and Summer26 MC statistical uncertainties as
            // 100% correlated with the corresponding Summer24 dataset.
            for (const char *era : {"Summer25", "Summer26"}) {
                const std::string suffix = std::string("_") + era + "_130X.root";

                if (filename.size() >= suffix.size() &&
                    filename.compare(filename.size() - suffix.size(),
                                    suffix.size(), suffix) == 0) {
                    filename.replace(filename.size() - suffix.size(),
                                    suffix.size(), "_Summer24_130X.root");
                    break;
                }
            }
            return "background:" + filename;
        }

        static const std::vector<std::string> run3HiggsinoPrefixes = {
            "SMS-Higgsino-N2C1-N2ToZN1-ZTo2L_TuneCP5_13p6TeV_madgraphMLM-pythia8_Summer",
            "SMS-Higgsino-N2N1-N2ToZN1-ZTo2L_TuneCP5_13p6TeV_madgraphMLM-pythia8_Summer",
        };
        static const std::vector<std::string> run3BinPrefixes = {
            "SMS-TChiWW_Bin-genHT-50-genMET-80_TuneCP5_13p6TeV_madgraphMLM-pythia8_Summer",
            "SMS-TChiWZ_Bin-genHT-50-genMET-80_TuneCP5_13p6TeV_madgraphMLM-pythia8_Summer",
            "SMS-TSlepSlep_Bin-genHT-50-genMET-80_TuneCP5_13p6TeV_madgraphMLM-pythia8_Summer",
        };
        static const std::vector<std::string> run2BinPrefixes = {
            "SMS-TChiWW_genHT-50_genMET-80_TuneCP5_13TeV-madgraphMLM-pythia8_Summer",
            "SMS-TChiWZ_genHT-50_genMET-80_TuneCP5_13TeV-madgraphMLM-pythia8_Summer",
            "SMS-TSlepSlep_genHT-50_genMET-80_TuneCP5_13TeV-madgraphMLM-pythia8_Summer",
        };
        static const std::vector<std::string> run3HiggsinoDirectories = {
            "Summer22_130X_SMS", "Summer22EE_130X_SMS",
            "Summer23_130X_SMS", "Summer23BPix_130X_SMS",
            "Summer24_130X_SMS", "Summer25_130X_SMS",
        };
        static const std::vector<std::string> run3BinDirectories = {
            "Summer23_130X_SMS", "Summer23BPix_130X_SMS",
            "Summer24_130X_SMS", "Summer25_130X_SMS",
        };
        static const std::vector<std::string> run2BinDirectories = {
            "Summer20UL16_106X_SMS", "Summer20UL16APV_106X_SMS",
        };

        auto normalizeSignalLineage = [&directory, &filename](
            const std::vector<std::string> &prefixes,
            const std::vector<std::string> &directories,
            const std::string &canonicalSuffix
        ) -> std::string {
            if (std::find(directories.begin(), directories.end(), directory) == directories.end()) {
                return "";
            }

            const std::string directorySuffix =
                "_" + directory.substr(0, directory.size() - 4) + ".root";
            if (filename.size() < directorySuffix.size() ||
                filename.compare(
                    filename.size() - directorySuffix.size(),
                    directorySuffix.size(),
                    directorySuffix) != 0) {
                return "";
            }

            for (const auto &prefix : prefixes) {
                if (filename.compare(0, prefix.size(), prefix) != 0) {
                    continue;
                }

                std::string normalized = filename;
                normalized.replace(
                    normalized.size() - directorySuffix.size(),
                    directorySuffix.size(),
                    canonicalSuffix);
                return "signal:" + normalized;
            }

            return "";
        };

        std::string run3SignalKey = normalizeSignalLineage(
            run3HiggsinoPrefixes, run3HiggsinoDirectories, "_Summer24_130X.root");
        if (run3SignalKey.empty()) {
            run3SignalKey = normalizeSignalLineage(
                run3BinPrefixes, run3BinDirectories, "_Summer24_130X.root");
        }
        if (!run3SignalKey.empty()) {
            return run3SignalKey;
        }

        const std::string run2SignalKey = normalizeSignalLineage(
            run2BinPrefixes, run2BinDirectories, "_Summer20UL16_106X.root");
        if (!run2SignalKey.empty()) {
            return run2SignalKey;
        }

        return "";
    };

    auto sumContributions = [&correlatedDatasetKey](const auto &contributions) {
        Triple acc = {0., 0., 0.};
        std::map<std::string, double> correlatedErrors;
        for (const auto &filePair : contributions) {
            const std::string &filePath = filePair.first;
            const Triple &values = filePair.second;
            acc[0] += values[0];
            acc[1] += values[1];

            const std::string key = correlatedDatasetKey(filePath);
            if (key.empty()) {
                acc[2] += values[2];
            } else {
                correlatedErrors[key] += std::sqrt(values[2]);
            }
        }
        for (const auto &entry : correlatedErrors) {
            acc[2] += entry.second * entry.second;
        }
        return acc;
    };

    // fileContribs[bin][group][filePath] -> Triple (sumW2 stored)
    std::map<std::string, std::map<std::string, std::map<std::string, Triple>>> fileContribs;

    // fileSystContribs[bin][group][syst][direction]["filePath"] -> Triple
    std::map<std::string, std::map<std::string, std::map<std::string, std::map<std::string, std::map<std::string, Triple>>>>> fileSystContribs;

    // Read all input JSONs and populate fileContribs and fileSystContribs
    for (const auto &fname : inputFiles) {
        std::ifstream ifs(fname);
        if (!ifs.is_open()) {
            std::cerr << "[mergeJSONs] Cannot open " << fname << "\n";
            return false;
        }
        json j;
        try {
            ifs >> j;
        } catch (const std::exception &e) {
            std::cerr << "[mergeJSONs] JSON parse error in " << fname << ": " << e.what() << "\n";
            return false;
        }

        for (auto &binItem : j.items()) {
            const std::string binName = binItem.key();
            const json &binContent = binItem.value();

            for (auto &sampleItem : binContent.items()) {
                const std::string origKey = sampleItem.key();
                const json &sampleObj = sampleItem.value();
                
                std::size_t pos_FAKE = origKey.find("_FAKES_");
                std::string group;
                
                if (pos_FAKE == std::string::npos) {
                    // normal (no fake suffix) -> resolve as before
                    group = resolveGroup(origKey);
                } else {
                    // base name = everything before _FAKES_
                    std::string baseName = origKey.substr(0, pos_FAKE);
                
                    // resolve where baseName should go (e.g. boson)
                    std::string baseGroup = resolveGroup(baseName);
                
                    // fake type = everything after "_FAKES_"
                    std::string fakeType = origKey.substr(pos_FAKE + 7); // 7 = length of "_FAKES_"
                
                    // final group becomes: <baseGroup>_FAKES_<type>
                    group = baseGroup + "_FAKES_" + fakeType;
                }

                // If the sample lists files, use them. Otherwise fall back to totals and
                // attribute to a synthetic key so totals are still captured.
                if (sampleObj.contains("files") && sampleObj["files"].is_object()) {
                    for (auto &fkv : sampleObj["files"].items()) {
                        const std::string filePath = fkv.key();
                        const json &fjson = fkv.value();

                        // --- read nominal ---
                        double fcnt = 0.0;
                        double fsumW = 0.0;
                        double fvar = 0.0; // store sumW2 internally

                        // support both legacy array-at-file-level or object-with-"nominal"
                        if (fjson.is_array()) {
                            if (fjson.size() > 0 && !fjson[0].is_null()) fcnt = fjson[0].get<double>();
                            if (fjson.size() > 1 && !fjson[1].is_null()) fsumW = fjson[1].get<double>();
                            if (fjson.size() > 2 && !fjson[2].is_null()) {
                                double ferr = fjson[2].get<double>();
                                fvar = ferr * ferr;
                            }
                        } else if (fjson.contains("nominal") && fjson["nominal"].is_array()) {
                            const auto &nom = fjson["nominal"];
                            if (nom.size() > 0 && !nom[0].is_null()) fcnt = nom[0].get<double>();
                            if (nom.size() > 1 && !nom[1].is_null()) fsumW = nom[1].get<double>();
                            if (nom.size() > 2 && !nom[2].is_null()) {
                                double ferr = nom[2].get<double>();
                                fvar = ferr * ferr;
                            }
                        } else {
                            // If neither format is present, leave zeros and warn minimally.
                            // (Don't abort; allow merging across partial outputs.)
                        }

                        auto &dst = fileContribs[binName][group][filePath];
                        dst[0] += fcnt;
                        dst[1] += fsumW;
                        dst[2] += fvar;

                        // --- read systematics (if present) ---
                        if (fjson.contains("systematics") && fjson["systematics"].is_object()) {
                            for (auto &systItem : fjson["systematics"].items()) {
                                const std::string systName = systItem.key();
                                const json &dirs = systItem.value();
                                if (!dirs.is_object()) continue;

                                for (auto &dirItem : dirs.items()) {
                                    const std::string direction = dirItem.key(); // "Up" or "Down" or other
                                    const json &arr = dirItem.value();

                                    double scnt = 0.0;
                                    double ssumW = 0.0;
                                    double svar = 0.0;

                                    if (arr.is_array()) {
                                        if (arr.size() > 0 && !arr[0].is_null()) scnt  = arr[0].get<double>();
                                        if (arr.size() > 1 && !arr[1].is_null()) ssumW = arr[1].get<double>();
                                        if (arr.size() > 2 && !arr[2].is_null()) {
                                            double serr = arr[2].get<double>();
                                            svar = serr * serr;
                                        }
                                    } else if (arr.is_object()) {
                                        // defensive: some producers might put a nested object; skip
                                        continue;
                                    }

                                    auto &sdst = fileSystContribs[binName][group][systName][direction][filePath];
                                    sdst[0] += scnt;
                                    sdst[1] += ssumW;
                                    sdst[2] += svar;
                                } // dirItem
                            } // systItem
                        } // has systematics
                    } // files loop
                } else {
                    std::cout << "[mergeJSONs] Need files key in JSON (bin=" << binName << ", sample=" << origKey << ")!\n";
                }
            } // end sampleItem
        } // end binItem
    } // end inputFiles loop

    // Generate luminosity variations from accumulated file-level nominal yields.
    // The directory, not the filename, identifies the campaign: some reused
    // Summer24 datasets have Summer25 or Summer26 appended to their names.
    // Run 2 UL uses the official CMS 5-nuisance correlated uncertainty matrix;
    // Run 3 uses per-year uncertainties, with Summer25_130X intentionally
    // omitted as the un-varied anchor.
    const std::map<std::string, std::vector<std::pair<std::string, double>>> lumiCampaigns = {
        {"Summer16_102X", {{"lumi_13TeV_2016", 0.010}, {"lumi_13TeV_correlated", 0.006}}},
        {"Summer20UL16APV_106X", {{"lumi_13TeV_2016", 0.010}, {"lumi_13TeV_correlated", 0.006}}},
        {"Summer20UL16_106X", {{"lumi_13TeV_2016", 0.010}, {"lumi_13TeV_correlated", 0.006}}},
        {"Fall17_102X", {{"lumi_13TeV_2017", 0.020}, {"lumi_13TeV_correlated", 0.009}, {"lumi_13TeV_1718", 0.006}}},
        {"Summer20UL17_106X", {{"lumi_13TeV_2017", 0.020}, {"lumi_13TeV_correlated", 0.009}, {"lumi_13TeV_1718", 0.006}}},
        {"Autumn18_102X", {{"lumi_13TeV_2018", 0.015}, {"lumi_13TeV_correlated", 0.020}, {"lumi_13TeV_1718", 0.002}}},
        {"Summer20UL18_106X", {{"lumi_13TeV_2018", 0.015}, {"lumi_13TeV_correlated", 0.020}, {"lumi_13TeV_1718", 0.002}}},
        {"Summer22_130X", {{"lumi_2022", 0.016}}},
        {"Summer22EE_130X", {{"lumi_2022", 0.016}}},
        {"Summer23_130X", {{"lumi_2023", 0.013}}},
        {"Summer23BPix_130X", {{"lumi_2023", 0.013}}},
        {"Summer24_130X", {{"lumi_2024", 0.014}}},
        // Summer25_130X is intentionally omitted as the un-varied anchor.
    };
    std::map<std::string, std::set<std::string>> inputSystNames;
    std::map<std::string, std::set<std::string>> generatedLumiNames;
    for (const auto &binPair : fileSystContribs)
        for (const auto &groupPair : binPair.second)
            for (const auto &syst : groupPair.second)
                inputSystNames[groupPair.first].insert(syst.first);

    for (const auto &binPair : fileContribs) {
        for (const auto &groupPair : binPair.second) {
            std::string groupLower = groupPair.first;
            std::transform(groupLower.begin(), groupLower.end(), groupLower.begin(),
                           [](unsigned char c) { return std::tolower(c); });
            if (groupLower.find("data_obs") != std::string::npos) continue;
            auto &systs = fileSystContribs[binPair.first][groupPair.first];

            for (const auto &filePair : groupPair.second) {
                const fs::path path(filePair.first);
                std::string directory = path.parent_path().filename().string();
                std::string lowerPath = directory + "/" + path.filename().string();
                std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(),
                               [](unsigned char c) { return std::tolower(c); });
                if (lowerPath.find("data") != std::string::npos) continue;

                for (const std::string suffix : {"_SMS", "_Cascades"}) {
                    if (directory.size() >= suffix.size() &&
                        directory.compare(directory.size() - suffix.size(), suffix.size(), suffix) == 0) {
                        directory.erase(directory.size() - suffix.size());
                        break;
                    }
                }
                const auto campaign = lumiCampaigns.find(directory);
                if (campaign == lumiCampaigns.end()) continue;

                for (const auto &[systName, uncertainty] : campaign->second) {
                    if (inputSystNames[groupPair.first].count(systName)) {
                        std::cerr << "[mergeJSONs] Input already contains reserved systematic "
                                  << systName << " (bin=" << binPair.first
                                  << ", group=" << groupPair.first << ")\n";
                        return false;
                    }
                    generatedLumiNames[groupPair.first].insert(systName);
                    for (const auto &variation : {std::make_pair("Up", 1. + uncertainty),
                                                   std::make_pair("Down", 1. - uncertainty)}) {
                        Triple varied = filePair.second;
                        varied[1] *= variation.second;
                        varied[2] *= variation.second * variation.second;
                        systs[systName][variation.first][filePair.first] = varied;
                    }
                }
            }
        }
    }

    // Build merged totals by summing file-level contributions.
    std::map<std::string, std::map<std::string, Triple>> merged; // merged[bin][group] -> arr
    for (const auto &binPair : fileContribs) {
        const std::string binName = binPair.first;
        for (const auto &groupPair : binPair.second) {
            const std::string group = groupPair.first;

            merged[binName][group] = sumContributions(groupPair.second);
        }
    }

    // Collect all systematic names (and directions) defined anywhere for each merged group
    std::map<std::string, std::map<std::string, std::set<std::string>>> groupSystDirs;
    for (const auto &binPair : fileSystContribs) {
        for (const auto &groupPair : binPair.second) {
            for (const auto &systPair : groupPair.second) {
                for (const auto &dirPair : systPair.second) {
                    groupSystDirs[groupPair.first][systPair.first].insert(dirPair.first);
                }
            }
        }
    }

    // Build merged systematics: files lacking systName contribute their nominal yield
    std::map<std::string, std::map<std::string, std::map<std::string, std::map<std::string, Triple>>>> mergedSyst;
    for (const auto &binPair : fileContribs) {
        const std::string &binName = binPair.first;
        for (const auto &groupPair : binPair.second) {
            const std::string &group = groupPair.first;
            auto itGroupSysts = groupSystDirs.find(group);
            if (itGroupSysts == groupSystDirs.end()) continue;

            for (const auto &systPair : itGroupSysts->second) {
                const std::string &systName = systPair.first;
                if (generatedLumiNames[group].count(systName) &&
                    !fileSystContribs.at(binName).at(group).count(systName)) {
                    continue;
                }
                for (const std::string &direction : systPair.second) {
                    // Start from nominal contributions of ALL files in this (bin, group)
                    auto effectiveFiles = groupPair.second;
                    auto itBin = fileSystContribs.find(binName);
                    if (itBin != fileSystContribs.end()) {
                        auto itGrp = itBin->second.find(group);
                        if (itGrp != itBin->second.end()) {
                            auto itSys = itGrp->second.find(systName);
                            if (itSys != itGrp->second.end()) {
                                auto itDir = itSys->second.find(direction);
                                if (itDir != itSys->second.end()) {
                                    for (const auto &fp : itDir->second) {
                                        effectiveFiles[fp.first] = fp.second;
                                    }
                                }
                            }
                        }
                    }
                    mergedSyst[binName][group][systName][direction] = sumContributions(effectiveFiles);
                }
            }
        }
    }

    // Prepare filesBreakdown (just reformat fileContribs) if requested
    auto filesBreakdown = fileContribs; // copy (nominal only); we'll build a richer outFiles when writing

    // ----- NEW: write one merged JSON per bin (robust to arbitrary job-grouping) -----
    auto make_safe = [](const std::string &s) -> std::string {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c == '/' || c == '\\' || isspace((unsigned char)c)) out.push_back('_');
            else out.push_back(c);
        }
        return out;
    };

    // If the caller passed a single merged name (e.g. "/some/path/group.json"), strip trailing ".json"
    std::string outBase = outMergedFile;
    const std::string jsuf = ".json";
    if (outBase.size() >= jsuf.size() && outBase.substr(outBase.size() - jsuf.size()) == jsuf) {
        outBase = outBase.substr(0, outBase.size() - jsuf.size());
    }

    // For each bin produce a separate merged file named: <outBase>_<sanitizedBin>.json
    for (const auto &binPair : merged) {
        const std::string &binName = binPair.first;
        const auto &samples = binPair.second;

        std::string safeBin = make_safe(binName);
        std::string outPath = outBase + "_" + safeBin + ".json";

        json single;
        for (const auto &samplePair : samples) {
            const std::string sampleName = samplePair.first;
            const auto &arr = samplePair.second;
            double err = std::sqrt(arr[2]); // arr[2] is sumW2

            // main entry with nominal
            json entry;
            entry["nominal"] = json::array({ arr[0], arr[1], err });

            // attach systematics if available for this bin/sample
            auto binSystIt = mergedSyst.find(binName);
            if (binSystIt != mergedSyst.end()) {
                auto sampleSystIt = binSystIt->second.find(sampleName);
                if (sampleSystIt != binSystIt->second.end()) {
                    for (const auto &systPair : sampleSystIt->second) {
                        const std::string &systName = systPair.first;
                        for (const auto &dirPair : systPair.second) {
                            const std::string &direction = dirPair.first;
                            const Triple &a = dirPair.second;
                            double aerr = std::sqrt(a[2]);
                            entry["systematics"][systName][direction] = json::array({ a[0], a[1], aerr });
                        }
                    }
                }
            }

            single[binName][sampleName] = entry;
        }

        // atomic-ish write: write to tmp then rename
        std::string tmpPath = outPath + ".tmp";
        std::ofstream ofs(tmpPath);
        if (!ofs.is_open()) {
            std::cerr << "[mergeJSONs] Failed to open output " << tmpPath << "\n";
            return false;
        }
        ofs << single.dump(4) << "\n";
        ofs.close();
        std::error_code ec;
        fs::rename(tmpPath, outPath, ec);
        if (ec) {
            std::cerr << "[mergeJSONs] Failed to rename " << tmpPath << " -> " << outPath << " : " << ec.message() << "\n";
            return false;
        }
    }

    // write per-file breakdown per bin if requested
    if (!outFilesFile.empty()) {
        json outFiles;
        for (const auto &binPair : fileContribs) {
            const std::string &binName = binPair.first;
            const auto &sampleMap = binPair.second;

            for (const auto &samplePair : sampleMap) {
                const std::string &sampleName = samplePair.first;

                for (const auto &filePair : samplePair.second) {
                    const std::string &filePath = filePair.first;
                    const auto &farr = filePair.second;

                    double fvar = farr[2];
                    double ferr = 0.0;
                    if (fvar != 0.0) ferr = std::sqrt(fvar);

                    // build per-file entry including systematics if present
                    json fileEntry;
                    fileEntry["nominal"] = json::array({ farr[0], farr[1], ferr });

                    // check for systematics for this file
                    auto binSIt = fileSystContribs.find(binName);
                    if (binSIt != fileSystContribs.end()) {
                        auto sampSIt = binSIt->second.find(sampleName);
                        if (sampSIt != binSIt->second.end()) {
                            for (const auto &systPair : sampSIt->second) {
                                const std::string &systName = systPair.first;
                                for (const auto &dirPair : systPair.second) {
                                    const std::string &direction = dirPair.first;
                                    auto fileSIt = dirPair.second.find(filePath);
                                    if (fileSIt != dirPair.second.end()) {
                                        const Triple &ta = fileSIt->second;
                                        double terr = (ta[2] != 0.0) ? std::sqrt(ta[2]) : 0.0;
                                        fileEntry["systematics"][systName][direction] = json::array({ ta[0], ta[1], terr });
                                    }
                                }
                            }
                        }
                    }

                    outFiles[binName][sampleName][filePath] = fileEntry;
                }
            }
        }

        // atomic-ish write
        std::ofstream ofs(outFilesFile + ".tmp");
        if (!ofs.is_open()) {
            std::cerr << "[mergeJSONs] Failed to open per-file output file: " << outFilesFile << "\n";
            return false;
        }
        ofs << outFiles.dump(4) << "\n";
        ofs.close();

        std::error_code ec;
        fs::rename(outFilesFile + ".tmp", outFilesFile, ec);
        if (ec) {
            std::cerr << "[mergeJSONs] Failed to rename tmp file -> " << outFilesFile << " : " << ec.message() << "\n";
            return false;
        }
    }

    return true;
}

int main(int argc, char **argv) {
    // Usage: prog merged output_directory [--per_file] [--processes <yaml>]
    if (argc < 3) {
        std::cerr << "Usage: " << argv[0] << " merged output_directory [--per_file] [--processes <yaml>]\n";
        return 1;
    }

    std::string outFile = argv[1];
    std::string jsonDir = argv[2];
    bool per_file = false;
    std::string processesYaml;

    // parse optional flags (flexible order)
    for (int i = 3; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--per_file") {
            per_file = true;
        } else if (arg == "--processes") {
            if (i + 1 < argc) {
                processesYaml = argv[++i];
            } else {
                std::cerr << "[mergeJSONs] --processes requires a YAML file path\n";
                return 1;
            }
        } else {
            std::cerr << "[mergeJSONs] Unknown option: " << arg << "\n";
            std::cerr << "Usage: " << argv[0] << " merged output_directory [--per_file] [--processes <yaml>]\n";
            return 1;
        }
    }

    // Normalize outFile: if user passed "something.json" strip the .json to avoid producing "something.json.json"
    std::string baseOut = outFile;
    const std::string suffix = ".json";
    if (baseOut.size() >= suffix.size()) {
        if (baseOut.substr(baseOut.size() - suffix.size()) == suffix) {
            baseOut = baseOut.substr(0, baseOut.size() - suffix.size());
        }
    }

    std::vector<std::string> inputs;
    for (const auto &entry : fs::directory_iterator(jsonDir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
            inputs.push_back(entry.path().string());
        }
    }

    if (inputs.empty()) {
        std::cerr << "[mergeJSONs] No JSON files found in " << jsonDir << "\n";
        return 2;
    }

    SampleTool ST;
    ST.LoadAllFromMaster();
    std::vector<std::string> preferredGroups;
    if (!processesYaml.empty()) {
        preferredGroups = ST.loadPreferredGroupsFromYaml(processesYaml);
        if (preferredGroups.empty())
            std::cerr << "[mergeJSONs] Warning: no preferred groups loaded from '" << processesYaml << "'\n";
    }

    std::string mergedName = baseOut + ".json";
    std::string filesName  = baseOut + "_files.json";

    bool success = per_file ?
        mergeJSONsFlattenedWithFileBreakdown(ST, inputs, mergedName, filesName, preferredGroups) :
        mergeJSONsFlattenedWithFileBreakdown(ST, inputs, mergedName, "", preferredGroups);

    if (!success) return 3;

    std::cout << "[mergeJSONs] Merged " << inputs.size() << " JSONs to " << mergedName << "\n";
    if (per_file) std::cout << "[mergeJSONs] Per-file breakdown written to " << filesName << "\n";

    return 0;
}
