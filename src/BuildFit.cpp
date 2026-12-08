#include "BuildFit.h"
#include <regex>
#include <stdexcept>
#include <tuple>

ch::Categories BuildFit::BuildCats(JSONFactory* j){
    ch::Categories cats{};
    int binNum=0;
    for (json::iterator it = j->j.begin(); it != j->j.end(); ++it) {
          //std::cout << it.key() <<"\n";
        cats.push_back( {binNum, it.key()} );
        binNum++;
    }
    return cats;
}

void BuildFit::BuildAsimovData(
        std::map<std::string, double>& obs_rates,
        JSONFactory* j
    ){
    //outer loop bin iterator
    for (json::iterator it = j->j.begin(); it != j->j.end(); ++it){
        //inner loop process iterator
        std::string binname = it.key();
        double totalBkg = 0;
        for (json::iterator it2 = it.value().begin(); it2 != it.value().end(); ++it2){
            
            if( BFTool::ContainsAnySubstring( it2.key(), sigkeys)){
                continue;
            }
            else{
                //get the wnevents, index 1 of array
                json json_array = it2.value();
                totalBkg += json_array[1].get<double>();
            }
        }
        obs_rates[binname] = double(int(totalBkg));
    }
}

std::vector<std::string> BuildFit::GetBkgProcs(JSONFactory* j){
	std::vector<std::string> bkgprocs{};

	for (json::iterator it = j->j.begin(); it != j->j.end(); ++it){
                //inner loop process iterator
                std::string binname = it.key();
                for (json::iterator it2 = it.value().begin(); it2 != it.value().end(); ++it2){
                      std::string proc = it2.key();
                      //std::cout<< proc<<"\n";
                        bool is_base = BFTool::ContainsAnySubstring(proc, fakes_skip_list);
                        bool has_fakes = BuildFit::HasProcFAKES(j, proc);
                        if(BFTool::ContainsAnySubstring(proc, sigkeys) || proc.find("data") != std::string::npos || proc.find("Data") != std::string::npos || proc.find("FAKES") != std::string::npos || (is_base && has_fakes)){
                                continue;
                        }
                        else{
				bkgprocs.push_back(proc);
			}
		}
	}//make this set unique 
	std::set<std::string> my_bkg_set(bkgprocs.begin(), bkgprocs.end());
	std::vector<std::string> bkgprocsunique(my_bkg_set.begin(), my_bkg_set.end());

	return bkgprocsunique;
}

std::vector<std::string> BuildFit::GetFakesProcs(JSONFactory* j){
	std::vector<std::string> fakeprocs{};

	for (json::iterator it = j->j.begin(); it != j->j.end(); ++it){
                //inner loop process iterator
                std::string binname = it.key();
                for (json::iterator it2 = it.value().begin(); it2 != it.value().end(); ++it2){
                        if(it2.key().find("FAKES") != std::string::npos){
				fakeprocs.push_back(it2.key());
			} else continue;
		}
	}//make this set unique 
	std::set<std::string> my_fake_set(fakeprocs.begin(), fakeprocs.end());
	std::vector<std::string> fakeprocsunique(my_fake_set.begin(), my_fake_set.end());

	return fakeprocsunique;
}

bool BuildFit::HasDataObs(JSONFactory* j) {
    for (auto &bin : j->j.items()) {
        for (auto &proc : bin.value().items()) {
            if (strcasecmp(proc.key().c_str(), "data_obs") == 0 || proc.key().find("data") != std::string::npos || proc.key().find("Data") != std::string::npos)
                return true;
        }
    }
    return false;
}

bool BuildFit::HasProcFAKES(JSONFactory* j, const std::string& check_proc) {
    for (auto &bin : j->j.items()) {
        for (auto &proc : bin.value().items()) {
            std::string key = proc.key();
            // Skip actual data keys
            if (strcasecmp(key.c_str(), "data_obs") == 0 || 
                key.find("data") != std::string::npos || 
                key.find("Data") != std::string::npos) 
                continue;
            if (key.find(check_proc + "_FAKES") != std::string::npos)
                return true;
        }
    }
    return false;
}

std::string BuildFit::GetSignalMass(const std::string &proc) {
     return "120";
}

std::string BuildFit::GetSignalProcName(const std::string &proc) {
    return SanitizeName(proc);
}

stringlist BuildFit::ExtractSignalDetails(std::string signalPoint)
{
    stringlist splitPoint = BFTool::SplitString(signalPoint, "_");

    std::string analysis = splitPoint[0];
    std::string channel = "dummy";

    std::string mass = GetSignalMass(signalPoint);

    return {analysis, channel, mass};
}

stringlist BuildFit::GetBinSet(JSONFactory* j){
    stringlist bins{};
        for (json::iterator it = j->j.begin(); it != j->j.end(); ++it) {
                //std::cout << it.key() <<"\n";
                bins.push_back(  it.key() );
        }
        return bins;
}

std::string BuildFit::SanitizeName(const std::string &s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (isalnum(c) || c == '_' || c == '-') out += c;
        else out += '_';
    }
    return out;
}

std::vector<std::string> BuildFit::WriteJsonAsFlatHists(
    JSONFactory* j,
    const std::string &outFile,
    std::map<std::string,double>* out_obs_rates,
    const std::string& sig,
    std::set<std::string>* skipped_bins,
    bool write_syst_hists
) {
    constexpr int IDX_RAW  = 0;
    constexpr int IDX_SUMW = 1;
    constexpr int IDX_ERR  = 2;

    TFile *f = TFile::Open(outFile.c_str(), "RECREATE");
    if (!f || f->IsZombie()) {
        std::cerr << "[ERROR] Could not create ROOT file " << outFile << std::endl;
        return {};
    }

    std::vector<std::string> kept_bins;
    int nWritten = 0;
    bool hasDataGlob = HasDataObs(j);

    // iterate bins once and decide per-bin whether we keep it or skip it
    for (auto itBin = j->j.begin(); itBin != j->j.end(); ++itBin) {
        const std::string origBin = itBin.key();
        json &binJson = itBin.value();

        bool hasBackground = false;
        bool hasDataEvents = false;
        bool hasSignal = false;

        // quick scan to decide whether to keep bin
        for (auto itProc = binJson.begin(); itProc != binJson.end(); ++itProc) {
            const std::string procOrig = itProc.key();

            // case-insensitive data detection on original name
            std::string low = procOrig;
            std::transform(low.begin(), low.end(), low.begin(), ::tolower);
            bool isData = (low.find("data") != std::string::npos);

            if (isData) {
                // If there is a data entry, consider "hasDataEvents" true if raw count > 0
                const json &valsObj = itProc.value();
                if (valsObj.contains("nominal")) {
                    const json &vals = valsObj["nominal"];
                    if (vals.is_array() && vals.size() > IDX_RAW) {
                        double nRaw = vals[IDX_RAW];
                        if (nRaw > 0) hasDataEvents = true;
                    }
                }
                continue;
            }

            if (BFTool::ContainsAnySubstring(procOrig, sigkeys)) {
                hasSignal = true;
                // still check background presence in other procs
                continue;
            }

            // non-signal, non-data -> consider as background candidate
            const json &valsObj = itProc.value();
            if (!valsObj.contains("nominal")) continue;
            const json &vals = valsObj["nominal"];
            if (!vals.is_array() || vals.size() <= IDX_SUMW) continue;
            double sumW = vals[IDX_SUMW];
            if (sumW > 0.0) {
                hasBackground = true;
                break; // no need to scan further -> this bin is keepable
            }
        } // end scan procs

        if (hasSignal && !hasBackground && !hasDataEvents) {
            std::cerr << "[WARNING] Skipping bin '" << origBin
                      << "' (signal present but no background or data)" << std::endl;
            if (skipped_bins) skipped_bins->insert(origBin);
            continue; // skip writing anything for this bin
        }

        // keep the bin
        kept_bins.push_back(origBin);

        // Now write histograms for all processes in this bin (backgrounds, data, signals if present)
        double binTotal = 0.0;
        int binRaw = 0;
        int binData = 0;

        for (auto itProc = binJson.begin(); itProc != binJson.end(); ++itProc) {
            const std::string procOrig = itProc.key();
            std::string low = procOrig;
            std::transform(low.begin(), low.end(), low.begin(), ::tolower);
            bool isData = (low.find("data") != std::string::npos);

            const json &valsObj = itProc.value();
            if (!valsObj.contains("nominal")) continue;
            const json &vals = valsObj["nominal"];
            if (!vals.is_array() || vals.size() <= IDX_ERR) continue;

            double nRaw = vals[IDX_RAW];
            double sumW = vals[IDX_SUMW];
            double err  = vals[IDX_ERR];

            // Build procName: if signal, turn into the datacard-style name, else keep original
            std::string procName = procOrig;
            if (BFTool::ContainsAnySubstring(procOrig, sigkeys)) {
                if (procOrig != sig) {
                    // skip signals not matching requested signalPoint
                    continue;
                }
                std::string prefix = GetSignalProcName(procOrig);
                std::string mass   = GetSignalMass(procOrig);
                procName = prefix + "_" + mass;
            }

            // Use original bin & proc names for CH compatibility (exact match)
            std::string hname = origBin + "__" + procName;
            if (!isData) {
                constexpr double kMinYield = 1e-8;
                const double kRelativeFloor = 1e-3;  // 0.1% of nominal
                double floor = std::max(kMinYield, kRelativeFloor * sumW);
                if (sumW < 0.0) {
                    sumW = floor;
                    err  = 0.0; // avoid injecting large variance from a clamped negative process into autoMCStats
                }

                if (!BFTool::ContainsAnySubstring(procOrig, sigkeys)) {
                    binTotal += sumW;
                    binRaw   += static_cast<int>(nRaw + 0.5);
                }

                TH1D *h = new TH1D(hname.c_str(), hname.c_str(), 1, 0, 1);
                h->Sumw2();
                h->SetBinContent(1, sumW);
                h->SetBinError(1, err);
                h->SetEntries(nRaw);
                h->Write();
                delete h;
                ++nWritten;

                // systematic variations (only needed when using shape nuisances, not lnN)
                if (write_syst_hists && valsObj.contains("systematics")) {
                    const json &systs = valsObj["systematics"];
                    for (auto itS = systs.begin(); itS != systs.end(); ++itS) {
                        const std::string systNameOrig = itS.key();
                        const std::string systName = SanitizeName(systNameOrig);
                        const json &ud = itS.value();

                        for (std::string_view udKey : {"Up", "Down"}) {
                            if (!ud.contains(std::string(udKey))) continue;

                            const json &arr = ud[std::string(udKey)];
                            if (!arr.is_array() || arr.size() <= IDX_ERR) continue;

                            double nRaw_ud = arr[IDX_RAW];
                            double sumW_ud = arr[IDX_SUMW];
                            double err_ud  = arr[IDX_ERR];

                            std::string hsyst = origBin + "__" + procName + "__" + systName + std::string(udKey);
                            //if (sumW > 0.0 && sumW_ud <= 0.0) {
                            if (sumW > 0.0 && sumW_ud < 0.0) {
                                // std::cout << "[WARNING] " << hsyst << " has negative yield (" << sumW_ud << "); replacing with " << floor << std::endl;
                                sumW_ud = floor;
                            }

                            TH1D *hs = new TH1D(hsyst.c_str(), hsyst.c_str(), 1, 0, 1);
                            hs->Sumw2();
                            hs->SetBinContent(1, sumW_ud);
                            hs->SetBinError(1, err_ud);
                            hs->SetEntries(nRaw_ud);
                            hs->Write();
                            delete hs;
                            ++nWritten;
                        }
                    }
                }
            } // end non-data
            else {
                // data_obs
                binData += static_cast<int>(nRaw + 0.5);
            }
        } // end per-process writing

        // Fill out_obs_rates only for kept bins
        if (out_obs_rates) {
            if (hasDataGlob) (*out_obs_rates)[origBin] = binData;
            else             (*out_obs_rates)[origBin] = binTotal;
        }

        double asimov_val = out_obs_rates ? (*out_obs_rates)[origBin] : binTotal;

        // Write data_obs (for both real data and asimov)
        std::string dataName = origBin + "__data_obs";

        TH1D *hdata = new TH1D(dataName.c_str(), dataName.c_str(), 1, 0, 1);
        hdata->Sumw2();
        hdata->SetBinContent(1, asimov_val);
        hdata->SetEntries(hasDataGlob ? binData : static_cast<int>(asimov_val + 0.5));
        hdata->Write();
        delete hdata;
    } // end per-bin

    f->Write();
    f->Close();
    delete f;

    std::cout << "[BuildFit] Wrote " << nWritten << " histograms to " << outFile << std::endl;
    return kept_bins;
}

ch::Categories BuildFit::BuildCatsFromList(const std::vector<std::string>& bin_names) {
    ch::Categories cats{};
    int binNum = 0;
    for (const auto &b : bin_names) {
        cats.push_back({binNum, b});
        ++binNum;
    }
    return cats;
}

void BuildFit::AddFloatingNorms(stringlist procs, const std::string& type, double val){
    cb.SetFlag("filters-use-regex", true);
    for (const auto& proc: procs){
        cb.cp().process({proc})
            .AddSyst(cb, "scale_"+proc, type, SystMap<>::init(val));
    }
    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddSharedFloatingNorm(const stringlist& procs, const std::string& nuis_name, const std::string& type, double val, std::pair<double, double> range){
    cb.SetFlag("filters-use-regex", true);
    cb.cp()
      .process(procs)   // all processes get the SAME nuisance
      .AddSyst(cb, nuis_name, type, SystMap<>::init(val));
    if (type == "rateParam") {
        cb.GetParameter(nuis_name)->set_range(range.first, range.second);
    }
    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddFloatingNormsGroupedByFakeType(
    const stringlist& fakesprocs,
    const std::string& type,
    double val)
{
    std::map<std::string, stringlist> groups;
    const std::regex re(R"((?:.*_)?(Run2|Run3)[^_]*_FAKES_(.+)$)");
    std::smatch m;

    for (const auto &fp : fakesprocs) {
        if (std::regex_search(fp, m, re)) {
            std::string run_tag = m[1].str();   // "Run2" or "Run3"
            std::string fake_type = m[2].str(); // "Elec" or "Muon" (or other)
            std::string key = run_tag + "_" + fake_type;
            groups[key].push_back(fp);
        } else {
            // fallback: if it has _FAKES_ but no Run tag, group under ALLRuns_<type>
            const std::string marker = "_FAKES_";
            auto pos = fp.find(marker);
            if (pos != std::string::npos) {
                std::string fake_type = fp.substr(pos + marker.size());
                std::string key = std::string("ALLRuns_") + fake_type;
                groups[key].push_back(fp);
                std::cerr << "[BuildFit] Warning: process '" << fp
                          << "' did not match Run2/Run3. grouped as '" << key << "'\n";
            } else {
                // completely malformed name -> warn and skip
                std::cerr << "[BuildFit] Warning: skipping process with unexpected name: '"
                          << fp << "' (no _FAKES_ token)\n";
            }
        }
    }

    // Create nuisances for each (Run,FakeType) group
    for (const auto &kv : groups) {
        const std::string &key = kv.first;    // e.g. "Run2_Elec" or "ALLRuns_Muon"
        const stringlist &procs = kv.second;
        if (procs.empty()) continue;

        std::string nuis_name = "scale_FAKES_" + key; // e.g. scale_FAKES_Run2_Elec
        if(type == "rateParam")
            AddSharedFloatingNorm(procs, nuis_name, type, val, {0.01, 7.0}); // bound rate parameter to avoid unphysical values
        else
            AddSharedFloatingNorm(procs, nuis_name, type, val);
    }
}

void BuildFit::AddFakeFamiliesAsSharedNorms(
    const std::vector<std::string>& truebkgprocs,
    const std::vector<std::string>& fakesprocs,
    const std::string& type,
    double val,
    const std::string& match_token,
    bool require_match)
{
    // Map stripped physics base -> full family (Run2 + Run3 + their fakes)
    std::map<std::string, std::vector<std::string>> families;

    for (const auto& base_full : truebkgprocs) {

        // Strip "_Run2" / "_Run3"
        std::string base = base_full;
        size_t run_pos = base.find("_Run");
        if (run_pos != std::string::npos)
            base = base.substr(0, run_pos);

        // Apply filtering logic on stripped physics name
        if (!match_token.empty()) {
            bool contains = (base.find(match_token) != std::string::npos);

            if (require_match && !contains) continue;
            if (!require_match && contains) continue;
        }

        // Add true background process (Run2 or Run3)
        families[base].push_back(base_full);

        // Attach matching fake processes for THIS run-specific base
        for (const auto& fp : fakesprocs) {
            if (fp.rfind(base_full + "_FAKES", 0) == 0) {
                families[base].push_back(fp);
            }
        }
    }

    // Now create one nuisance per physics base
    for (const auto& kv : families) {

        const std::string& base = kv.first;
        const std::vector<std::string>& family = kv.second;

        if (family.empty()) continue;

        const std::string nuis_name = "scale_" + base;
        AddSharedFloatingNorm(family, nuis_name, type, val);
    }
}

void BuildFit::AddShapeSystsFromJSON(
    JSONFactory* j,
    const std::vector<std::string>& kept_bins,
    bool write_err_ratio_histograms,
    const std::string& signalPoint
) {
    constexpr int IDX_SUMW = 1;

    struct SystYields {
        double nominal = 0.;
        double up = 0.;
        double down = 0.;
        std::vector<std::pair<std::string, std::string>> binProcs;
    };

    const std::regex rToken(R"(_R(lt)?[0-9]+(_[0-9]+)?(?=_|$))");
    const std::regex mToken(R"(_M(lt)?[0-9]+(_[0-9]+)?(?=_|$))");
    const std::regex qualityToken(R"(_(Gold|Silver|Bronze)(?=_|$))");
    const std::regex channelSuffix(R"(_(OS_(ee|emu|mumu)|OSOF[a-zA-Z]*|OSSF[a-zA-Z]*|SS[a-zA-Z]*)$)");

    std::set<std::string> kept_set(kept_bins.begin(), kept_bins.end());
    std::map<std::tuple<std::string, std::string, std::string>, SystYields> yieldsBySystAndGroup;

    for (const auto& itBin : j->j.items()) {
        const std::string& bin = itBin.key();
        if (!kept_set.count(bin)) continue; // skip bins that were dropped

        const json& binJson = itBin.value();

        for (const auto& itProc : binJson.items()) {
            const std::string proc = itProc.key();
            const json& valsObj = itProc.value();

            const bool isSignalProc = BFTool::ContainsAnySubstring(proc, sigkeys);
            if (isSignalProc && proc != signalPoint) continue;

            std::string chProc = proc;
            if (isSignalProc) {
                chProc = GetSignalProcName(proc);
            }

            if (!valsObj.contains("nominal")) continue;
            if (!valsObj.contains("systematics")) continue;

            const json& nominal = valsObj["nominal"];
            if (!nominal.is_array() || nominal.size() <= IDX_SUMW) continue;

            const double nominalYield = nominal[IDX_SUMW];
            if (!std::isfinite(nominalYield) || nominalYield <= 0.) continue;

            const json& systs = valsObj["systematics"];

            for (const auto& itS : systs.items()) {
                const std::string systKey = itS.key();
                const json& ud = itS.value();

                if (!ud.contains("Up") || !ud.contains("Down")) continue;

                const json& upArr   = ud["Up"];
                const json& downArr = ud["Down"];

                if (!upArr.is_array()   || upArr.size()   <= IDX_SUMW) continue;
                if (!downArr.is_array() || downArr.size() <= IDX_SUMW) continue;

                const double upYield   = upArr[IDX_SUMW];
                const double downYield = downArr[IDX_SUMW];

                const double upRatio   = upYield   / nominalYield;
                const double downRatio = downYield / nominalYield;

                if (!std::isfinite(upRatio)   || upRatio   <= 0.) continue;
                if (!std::isfinite(downRatio) || downRatio <= 0.) continue;

                const bool allBins = systKey.find("tnp_") != std::string::npos ||
                                     systKey.find("PDF") != std::string::npos ||
                                     systKey.find("MuR") != std::string::npos ||
                                     systKey.find("Jes") != std::string::npos ||
                                     systKey.find("Jer") != std::string::npos ||
                                     systKey.find("UnClust") != std::string::npos ||
                                     systKey.find("METtrig") != std::string::npos ||
                                     systKey.find("Pile") != std::string::npos ||
                                     systKey.find("Btag") != std::string::npos ||
                                     systKey.find("MuF") != std::string::npos;
                const bool btag = false; //systKey.find("Btag") != std::string::npos;
                const bool kinematic = false; // systKey.find("Pile") != std::string::npos; // ||
                                    //    systKey.find("Jes") != std::string::npos ||
                                    //    systKey.find("Jer") != std::string::npos ||
                                    //    systKey.find("UnClust") != std::string::npos;

                std::string groupKey = bin;
                if (allBins) {
                    groupKey.clear();
                } else if (btag || kinematic) {
                    groupKey = std::regex_replace(groupKey, rToken, "");
                    groupKey = std::regex_replace(groupKey, mToken, "");
                    if (btag) {
                        groupKey = std::regex_replace(groupKey, qualityToken, "");
                        groupKey = std::regex_replace(groupKey, channelSuffix, "");
                    }
                }

                const std::string processGroup = isSignalProc ? chProc : "";
                SystYields& yields = yieldsBySystAndGroup[{systKey, groupKey, processGroup}];
                yields.nominal += nominalYield;
                yields.up += upYield;
                yields.down += downYield;
                yields.binProcs.emplace_back(bin, chProc);
            }
        }
    }

    // Snapshot processes without systematics so each filtered AddSyst() call is O(1) in syst count
    // rather than copying an O(N)-growing cb.systs_ vector on every call.
    ch::CombineHarvester cb_procs = cb.cp();
    cb_procs.FilterSysts([](ch::Systematic const*) { return true; });

    std::map<std::string, std::vector<double>> errRatiosBySyst;
    for (const auto& [systAndGroup, yields] : yieldsBySystAndGroup) {
        const std::string& systKey = std::get<0>(systAndGroup);
        if (!std::isfinite(yields.nominal) || yields.nominal <= 0.) continue;
        if (!std::isfinite(yields.up) || yields.up <= 0.) continue;
        if (!std::isfinite(yields.down) || yields.down <= 0.) continue;

        const double integral_upRatio = yields.up / yields.nominal;
        const double integral_downRatio = yields.down / yields.nominal;
        if (!std::isfinite(integral_upRatio) || integral_upRatio <= 0.) continue;
        if (!std::isfinite(integral_downRatio) || integral_downRatio <= 0.) continue;

        double err_Ratio = 1. + (integral_upRatio - integral_downRatio) /
                                       (integral_upRatio + integral_downRatio);
        const std::string systName = SanitizeName(systKey);
        if (write_err_ratio_histograms) {
            errRatiosBySyst[systName].push_back(err_Ratio);
        }

        // if symmetrized err is 1 or unreasonable skip adding systematic
        if (err_Ratio == 1. || err_Ratio < 0.01 || err_Ratio > 1.99) continue;
        // Group exact (bin, proc) pairs by sorted process list to preserve the exact set of
        // affected entries without Cartesian-product leakage while minimizing CH filter calls.
        std::map<std::string, std::vector<std::string>> procsByBin;
        for (const auto& [bin, proc] : yields.binProcs) {
            procsByBin[bin].push_back(proc);
        }
        std::map<std::vector<std::string>, std::vector<std::string>> binsByProcSet;
        for (auto& [bin, procs] : procsByBin) {
            std::sort(procs.begin(), procs.end());
            procs.erase(std::unique(procs.begin(), procs.end()), procs.end());
            binsByProcSet[procs].push_back(bin);
        }
        for (const auto& [procs, bins] : binsByProcSet) {
            cb_procs.cp().bin(bins).process(procs)
                .AddSyst(cb, systName, "lnN", SystMap<>::init(err_Ratio));
        }
    }

    if (write_err_ratio_histograms) {
        const std::filesystem::path jsonPath(j->json_file_name);
        const std::string outputName = jsonPath.stem().empty()
            ? "err_Ratio.root"
            : jsonPath.stem().string() + "_err_Ratio.root";
        const std::filesystem::path outputPath = jsonPath.parent_path() / outputName;
        TFile outputFile(outputPath.string().c_str(), "RECREATE");
        if (outputFile.IsZombie()) {
            throw std::runtime_error("Could not create err_Ratio histogram file " + outputPath.string());
        }

        for (const auto& [systName, values] : errRatiosBySyst) {
            TH1D histogram(
                systName.c_str(),
                (systName + ";err_Ratio;Number of groups").c_str(), 100, 0., 2.
            );
            for (double value : values) {
                histogram.Fill(value);
            }
            if (histogram.Write() <= 0) {
                throw std::runtime_error("Could not write err_Ratio histogram " + systName +
                                         " to " + outputPath.string());
            }
        }
        outputFile.Close();
        std::cout << "[BuildFit] Wrote err_Ratio histograms to " << outputPath << std::endl;
    }
}

std::string BuildFit::GetMatchingBin(const std::string& bin, const std::string& token, const std::string& match_token){
    size_t pos = bin.find(token);
    std::string match_bin = bin;
    if (pos != std::string::npos)
        match_bin.replace(pos, token.length(), match_token);
    return match_bin;
}

void BuildFit::AddZSys(const stringlist& binset, const stringlist& procs){
    cb.SetFlag("filters-use-regex", true);
    cb.cp().process(procs).bin({".*2L.*0J.*OffZ"})
        .AddSyst(cb, "Z_2L_0J", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*2L.*1J.*OffZ"})
        .AddSyst(cb, "Z_2L_1J", "lnN", SystMap<>::init(1.10));
    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddRaSys(const stringlist& binset, const stringlist& procs){
    cb.SetFlag("filters-use-regex", true);
    cb.cp().process(procs).bin({".*3L.*0J.*Ah.*"})
        .AddSyst(cb, "Ra_3L_0J", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*3L.*1J.*Ah.*"})
        .AddSyst(cb, "Ra_3L_1J", "lnN", SystMap<>::init(1.10));
    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddPTISRSys(const stringlist& binset, const stringlist& procs){
    cb.SetFlag("filters-use-regex", true);

    // overall Run2 to Run3 PTISR factor
    cb.cp().process(procs).bin({".*Run3.*_P.*"})
        .AddSyst(cb, "Run3_PTISR", "lnN", SystMap<>::init(1.20));

    cb.cp().process(procs).bin({".*Run2.*2L.*0J.*P350.*"})
        .AddSyst(cb, "Run2_PTISR_2L_0J", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run2.*2L.*1J.*P350.*"})
        .AddSyst(cb, "Run2_PTISR_2L_1J", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run2.*3L.*0J.*P300.*"})
        .AddSyst(cb, "Run2_PTISR_3L_0J", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run2.*3L.*1J.*P300.*"})
        .AddSyst(cb, "Run2_PTISR_3L_1J", "lnN", SystMap<>::init(1.10));

    cb.cp().process(procs).bin({".*Run3.*2L.*0J.*P350.*"})
        .AddSyst(cb, "Run3_PTISR_2L_0J", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*2L.*1J.*P350.*"})
        .AddSyst(cb, "Run3_PTISR_2L_1J", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*3L.*0J.*P300.*"})
        .AddSyst(cb, "Run3_PTISR_3L_0J", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*3L.*1J.*P300.*"})
        .AddSyst(cb, "Run3_PTISR_3L_1J", "lnN", SystMap<>::init(1.10));

    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddFAKETransferSys(const stringlist& binset){
    cb.SetFlag("filters-use-regex", true);
// turn on SIP3D after unblinding

    cb.cp().bin({".*Run2.*Bronze.*"}).process({".*FAKES.*Muon.*"})
       .AddSyst(cb, "Run2_IDISO_Muon", "lnN", SystMap<>::init(1.30));
   
    cb.cp().bin({".*Run2.*Bronze.*"}).process({".*FAKES.*Elec.*"})
       .AddSyst(cb, "Run2_IDISO_Elec", "lnN", SystMap<>::init(1.30));
   
//     cb.cp().bin({".*Run2.*Silver.*"}).process({".*FAKES.*Muon.*"})
//       .AddSyst(cb, "Run2_SIP3D_Muon", "lnN", SystMap<>::init(1.30));
   
//     cb.cp().bin({".*Run2.*Silver.*"}).process({".*FAKES.*Elec.*"})
//       .AddSyst(cb, "Run2_SIP3D_Elec", "lnN", SystMap<>::init(1.30));
   
    cb.cp().bin({".*Run3.*Bronze.*"}).process({".*FAKES.*Muon.*"})
       .AddSyst(cb, "Run3_IDISO_Muon", "lnN", SystMap<>::init(1.30));
   
    cb.cp().bin({".*Run3.*Bronze.*"}).process({".*FAKES.*Elec.*"})
       .AddSyst(cb, "Run3_IDISO_Elec", "lnN", SystMap<>::init(1.30));
   
//     cb.cp().bin({".*Run3.*Silver.*"}).process({".*FAKES.*Muon.*"})
//       .AddSyst(cb, "Run3_SIP3D_Muon", "lnN", SystMap<>::init(1.30));
   
//     cb.cp().bin({".*Run3.*Silver.*"}).process({".*FAKES.*Elec.*"})
//       .AddSyst(cb, "Run3_SIP3D_Elec", "lnN", SystMap<>::init(1.30));

     cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddSilverBronzeGlobal(const stringlist& procs){
     cb.SetFlag("filters-use-regex", true);

     cb.cp().bin({".*Run2.*Bronze.*e.*"}).process(procs)
       .AddSyst(cb, "Run2_nonfake_Bronze_el", "lnN", SystMap<>::init(1.1));

     cb.cp().bin({".*Run2.*Bronze.*mu.*"}).process(procs)
       .AddSyst(cb, "Run2_nonfake_Bronze_mu", "lnN", SystMap<>::init(1.1));

     cb.cp().bin({".*Run2.*Silver.*e.*"}).process(procs)
       .AddSyst(cb, "Run2_nonfake_Silver_el", "lnN", SystMap<>::init(1.1));

     cb.cp().bin({".*Run2.*Silver.*mu.*"}).process(procs)
       .AddSyst(cb, "Run2_nonfake_Silver_mu", "lnN", SystMap<>::init(1.1));

     cb.cp().bin({".*Run3.*Bronze.*e.*"}).process(procs)
       .AddSyst(cb, "Run3_nonfake_Bronze_el", "lnN", SystMap<>::init(1.1));

     cb.cp().bin({".*Run3.*Bronze.*mu.*"}).process(procs)
       .AddSyst(cb, "Run3_nonfake_Bronze_mu", "lnN", SystMap<>::init(1.1));

     cb.cp().bin({".*Run3.*Silver.*e.*"}).process(procs)
       .AddSyst(cb, "Run3_nonfake_Silver_el", "lnN", SystMap<>::init(1.1));

     cb.cp().bin({".*Run3.*Silver.*mu.*"}).process(procs)
       .AddSyst(cb, "Run3_nonfake_Silver_mu", "lnN", SystMap<>::init(1.1));
    
     cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddSameSignSys(const stringlist& binset, const stringlist& procs){
    cb.SetFlag("filters-use-regex", true);
    cb.cp().process(procs).bin({".*Run2.*2L.*_SS.*"})
        .AddSyst(cb, "Run2_SameSign_2L", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run2.*3L.*_SS.*"})
        .AddSyst(cb, "Run2_SameSign_3L", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*2L.*_SS.*"})
        .AddSyst(cb, "Run3_SameSign_2L", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*3L.*_SS.*"})
        .AddSyst(cb, "Run3_SameSign_3L", "lnN", SystMap<>::init(1.10));
    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddOSOFSys(const stringlist& binset, const stringlist& procs){
    cb.SetFlag("filters-use-regex", true);

    cb.cp().process(procs).bin({".*Run2.*2L.*_OS_emu.*"})
        .AddSyst(cb, "Run2_OSOF_2L", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*2L.*_OS_emu.*"})
        .AddSyst(cb, "Run3_OSOF_2L", "lnN", SystMap<>::init(1.10));

    cb.cp().process(procs).bin({".*Run2.*3L.*_OSOFa.*"})
        .AddSyst(cb, "Run2_OSOF_3L", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*3L.*_OSOFa.*"})
        .AddSyst(cb, "Run3_OSOF_3L", "lnN", SystMap<>::init(1.10));

    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddOSSFSys(const stringlist& binset, const stringlist& procs){
    cb.SetFlag("filters-use-regex", true);

    cb.cp().process(procs).bin({".*Run2.*2L.*_OS_(ee|mumu).*"})
        .AddSyst(cb, "Run2_OSSF_2L", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*2L.*_OS_(ee|mumu).*"})
        .AddSyst(cb, "Run3_OSSF_2L", "lnN", SystMap<>::init(1.10));

    cb.cp().process(procs).bin({".*Run2.*3L.*_OSSFa.*"})
        .AddSyst(cb, "Run2_OSSF_3L", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*3L.*_OSSFa.*"})
        .AddSyst(cb, "Run3_OSSF_3L", "lnN", SystMap<>::init(1.10));

    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddLepHemiSys(const stringlist& binset, const stringlist& procs){
    cb.SetFlag("filters-use-regex", true);
    cb.cp().process(procs).bin({".*Run2.*4L.*_31.*"})
        .AddSyst(cb, "Run2_4L_LepHemi", "lnN", SystMap<>::init(1.10));
    cb.cp().process(procs).bin({".*Run3.*4L.*_31.*"})
        .AddSyst(cb, "Run3_4L_LepHemi", "lnN", SystMap<>::init(1.10));
    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::AddBtagSys(const stringlist& binset, const stringlist& procs){
    cb.SetFlag("filters-use-regex", true);

    cb.cp().process(procs).bin({".*Run2.*2L.*0J.*P250.*Btag.*"})
        .AddSyst(cb, "Run2_Btag_2L_0J_PTISR", "lnN", SystMap<>::init(1.20));
    cb.cp().process(procs).bin({".*Run2.*2L.*1J.*P200.*Btag.*"})
        .AddSyst(cb, "Run2_Btag_2L_1J_PTISR", "lnN", SystMap<>::init(1.20));
    cb.cp().process(procs).bin({".*Run2.*3L.*0J.*P200.*Btag.*"})
        .AddSyst(cb, "Run2_Btag_3L_0J_PTISR", "lnN", SystMap<>::init(1.20));
    cb.cp().process(procs).bin({".*Run2.*3L.*1J.*P200.*Btag.*"})
        .AddSyst(cb, "Run2_Btag_3L_1J_PTISR", "lnN", SystMap<>::init(1.20));
    cb.cp().process(procs).bin({".*Run2.*4L.*Btag.*"})
        .AddSyst(cb, "Run2_Btag_4L", "lnN", SystMap<>::init(1.20));

    cb.cp().process(procs).bin({".*Run3.*2L.*0J.*P250.*Btag.*"})
        .AddSyst(cb, "Run3_Btag_2L_0J_PTISR", "lnN", SystMap<>::init(1.20));
    cb.cp().process(procs).bin({".*Run3.*2L.*1J.*P200.*Btag.*"})
        .AddSyst(cb, "Run3_Btag_2L_1J_PTISR", "lnN", SystMap<>::init(1.20));
    cb.cp().process(procs).bin({".*Run3.*3L.*0J.*P200.*Btag.*"})
        .AddSyst(cb, "Run3_Btag_3L_0J_PTISR", "lnN", SystMap<>::init(1.20));
    cb.cp().process(procs).bin({".*Run3.*3L.*1J.*P200.*Btag.*"})
        .AddSyst(cb, "Run3_Btag_3L_1J_PTISR", "lnN", SystMap<>::init(1.20));
    cb.cp().process(procs).bin({".*Run3.*4L.*Btag.*"})
        .AddSyst(cb, "Run3_Btag_4L", "lnN", SystMap<>::init(1.20));

    cb.SetFlag("filters-use-regex", false);
}

void BuildFit::BuildFitSkeleton(JSONFactory* j, const std::string& signalPoint, const std::string& datacard_dir){
    std::map<std::string, double> obs_rates;
    stringlist truebkgprocs = GetBkgProcs(j);
    stringlist fakesprocs = GetFakesProcs(j);
    stringlist bkgprocs;
    bkgprocs.reserve(truebkgprocs.size() + fakesprocs.size());
    bkgprocs.insert(bkgprocs.end(), truebkgprocs.begin(), truebkgprocs.end());
    bkgprocs.insert(bkgprocs.end(), fakesprocs.begin(), fakesprocs.end());

    stringlist signalDetails = ExtractSignalDetails(signalPoint);

    // Build path for json->root output
    std::filesystem::path p(j->json_file_name);
    std::string json_to_root_file = (p.parent_path() / "datacards" / signalPoint / "json_shapes_flat.root").string();

    // 1) Write ROOT file and get the kept bins (this also fills obs_rates)
    std::cout << "Writing root file\n";
    std::set<std::string> skipped_bins;
    stringlist kept_bins = WriteJsonAsFlatHists(j, json_to_root_file, &obs_rates, signalPoint, &skipped_bins);

    if (kept_bins.empty()) {
        throw std::runtime_error("No bins kept after filtering signal-only bins. Aborting.");
    }
    std::cout << "Wrote root file\n";

    // 2) Build CH categories from the kept bin list
    ch::Categories cats = BuildCatsFromList(kept_bins);

    // 3) Register observations/processes using cats
    //cb.SetVerbosity(3);
    cb.AddObservations({"*"}, {signalDetails[0]}, {"13.6TeV"}, {signalDetails[1]}, cats);
    cb.AddProcesses({"*"}, {signalDetails[0]}, {"13.6TeV"}, {signalDetails[1]}, bkgprocs, cats, false);
    std::string sigProcPrefix = GetSignalProcName(signalPoint);
    std::string sigMass = GetSignalMass(signalPoint);
    cb.AddProcesses({sigMass}, {signalDetails[0]}, {"13.6TeV"}, {signalDetails[1]}, {sigProcPrefix}, cats, true);

    // 4) Register shape systematics only for kept bins
    AddShapeSystsFromJSON(j, kept_bins, false, signalPoint);
    std::cout << "Added shape systs\n";

    // 5) Extract shapes (backgrounds + signals for kept bins)
    cb.cp().backgrounds().ExtractShapes(json_to_root_file, "$BIN__$PROCESS", "$BIN__$PROCESS__$SYSTEMATIC");
    cb.cp().signals().ExtractShapes(json_to_root_file, "$BIN__$PROCESS_$MASS", "$BIN__$PROCESS_$MASS__$SYSTEMATIC");
    cb.FilterProcs([](ch::Process const *p){ return p->rate() <= 0; });

    // 6) Add Systematics
    // Turn on autoMCstats
    // cb.cp().SetAutoMCStats(cb, 0.); // Second arg is event threshold. 0. is default setting

    // All non-triboson processes -> rateParam
    // AddFakeFamiliesAsSharedNorms(truebkgprocs, fakesprocs, "rateParam", 1.0, "triboson", false /* exclude triboson */);
    // Only triboson processes -> lnN 1.4
    // AddFakeFamiliesAsSharedNorms(truebkgprocs, fakesprocs, "lnN", 1.4, "triboson", true /* include only triboson */);
    // NEW implement all proc rates as lnNs with 50% prior
    AddFakeFamiliesAsSharedNorms(truebkgprocs, fakesprocs, "lnN", 1.5, "", false /* include only triboson */);
    AddFloatingNormsGroupedByFakeType(fakesprocs, "rateParam", 1.0); // add fakes as rate parameters
    // AddFloatingNormsGroupedByFakeType(fakesprocs, "lnN", 2.0); // implement all fake rates as lnNs with 100% prior

    AddFAKETransferSys(kept_bins);
    AddPTISRSys(kept_bins, bkgprocs);
    AddSameSignSys(kept_bins, bkgprocs);
    AddOSOFSys(kept_bins, bkgprocs);
    AddLepHemiSys(kept_bins, bkgprocs);
    AddBtagSys(kept_bins, bkgprocs);

    cb.FilterSysts([](ch::Systematic const *s){ return s->value_u() == 1.0 && s->value_d() == 1.0; });
    std::cout << "Added all systs\n";
    //std::cout << "Printing systematics..." << std::endl; cb.PrintSysts();
    //cb.PrintAll();

    TFile* json_root_file = TFile::Open(json_to_root_file.c_str(), "UPDATE");
    if (!json_root_file || json_root_file->IsZombie()) {
        throw std::runtime_error("Cannot open " + json_to_root_file);
    }
    std::cout << "Writing datacard\n";
    cb.WriteDatacard(datacard_dir+"/"+signalPoint+"/"+signalPoint+".txt", *json_root_file);
    json_root_file->Close();
    delete json_root_file;
}
