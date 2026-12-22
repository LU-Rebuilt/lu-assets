#pragma once
#include "fmod/fev/fev_types.h"
#include "fmod/fsb/fsb_types.h"

#include <map>
#include <string>
#include <vector>

namespace lu::assets {

// FMOD Designer 4.32 project (.fdp) generation from a FEV.
//
// The goal is a project that FMOD Designer 4.32.09 (the Designer generation that
// built LEGO Universe's audio; its fmod_designercl.exe writes FEV version
// 0x00400000) builds back into the same FEV. Every setting the FEV holds is written
// as the .fdp setting Designer derives it from; the mapping was established by
// building projects with fmod_designercl.exe and comparing the resulting FEVs (see
// src/fmod/fdp/README.md). Settings a FEV does not keep (notes, UI state, GUIDs of
// objects other than events) get Designer's defaults or deterministic GUIDs.
//
// Input: a FEV1 FevFile of version 0x00400000 or older (convert newer RIFF files with
// fev_downgrade_to_v40 first).

struct FdpBankSettings {
    // _PC_format: the codec Designer encodes the bank's FSB with: PCM, ADPCM, MP2,
    // MP3, XMA, GCADPCM, VAG or CELT. LU's banks are MP2.
    std::string format = "MP2";
    // _PC_quality, 1-100. For MP2 Designer encodes at about 3.2 x quality kbit/s
    // (50 = 160 kbit/s, LU's rate; measured by building at each quality).
    int quality = 50;
    int optimise_sample_rate = 0;
    int force_software = 1;
};

struct FdpWriteOptions {
    // The FSB encryption key Designer should use (_PC_encryptionkey).
    std::string encryption_key = "1024442297";
    // Per-bank FSB settings, by bank name (from the bank's FSB; defaults otherwise).
    std::map<std::string, FdpBankSettings> banks;
    // Each bank's FSB sample headers, by bank name, in FSB order. They give the
    // bank's waveform list its order and the per-sample defaults (frequency, volume,
    // pan, priority, 3D distances). Without them those take Designer's defaults.
    std::map<std::string, std::vector<FsbSampleHeader>> bank_samples;
    // Per-sample <quality> overrides, by bank name, indexed like bank_samples: -1
    // means the bank's _PC_quality applies (Designer's own default).
    std::map<std::string, std::vector<int>> sample_quality;
    // The project's languages, in order, and the index of the primary one (also made
    // the current language). Empty: the single language "default". A RIFF FEV lists
    // them in its LANG chunk (FevRiffData::languages / primary_language); Designer
    // writes them back in this order with the primary index after them.
    std::vector<std::string> languages;
    uint32_t primary_language = 0;
};

// What the project could not keep as the FEV has it. Older Designers built some
// settings Designer 4.32 refuses to build; the project gets the nearest setting 4.32
// accepts and each such change is listed here.
struct FdpWriteReport {
    std::vector<std::string> changed;
    // Effect curve points with more digits than Designer keeps. The project builds them as
    // the FEV has them, but once Designer saves it, they are rounded to 6 digits: too little
    // to hear, though the FEV built after that is no longer byte-identical.
    size_t points_rounded_on_save = 0;
};

std::string fdp_write(const FevFile& fev, const FdpWriteOptions& options = {}, FdpWriteReport* report = nullptr);

} // namespace lu::assets
