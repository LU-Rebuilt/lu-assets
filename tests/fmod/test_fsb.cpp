#include <cmath>
#include <gtest/gtest.h>
#include "fmod/fsb/fsb_reader.h"
#include "fmod/fsb/fsb_writer.h"
#include "fmod/fev/fev_reader.h"
#include "common/md5/md5.h"

#include <array>
#include <cstring>
#include <vector>

using namespace lu::assets;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// Build a minimal decrypted FSB4 header (48 bytes) with given fields.
static std::vector<uint8_t> make_fsb4_header(uint32_t num_samples,
                                              uint32_t shdrsize,
                                              uint32_t datasize,
                                              uint32_t ck0,
                                              uint32_t ck1) {
    std::vector<uint8_t> hdr(48, 0);
    // magic "FSB4"
    hdr[0]='F'; hdr[1]='S'; hdr[2]='B'; hdr[3]='4';
    auto w = [&](size_t off, uint32_t v) {
        std::memcpy(hdr.data() + off, &v, 4);
    };
    w(4,  num_samples);
    w(8,  shdrsize);
    w(12, datasize);
    w(16, 0x00040000u);  // version FSB4
    w(20, 0x00000044u);  // mode
    w(24, ck0);          // bank_checksums[0]
    w(28, ck1);          // bank_checksums[1]
    return hdr;
}

// Apply the FMOD cipher to 'n' bytes of a buffer (encryption direction).
// Encryption:  ciphertext[i] = bit_reverse(plaintext[i] XOR key[i % key_len])
// Decryption:  plaintext[i]  = bit_reverse(ciphertext[i]) XOR key[i % key_len]
// (The cipher is NOT self-inverse.)
static void encrypt_fsb_region(std::vector<uint8_t>& buf, size_t start, size_t end,
                                std::string_view key) {
    const size_t key_len = key.size();
    for (size_t i = start; i < end && i < buf.size(); ++i) {
        buf[i] = fsb_bit_reverse(buf[i] ^ static_cast<uint8_t>(key[i % key_len]));
    }
}

// Encrypt a complete FSB4 file (entire file) using the given key.
// The cipher covers the whole file — headers AND audio sample data.
static std::vector<uint8_t> encrypt_fsb4_file(const std::vector<uint8_t>& plain,
                                               std::string_view key) {
    std::vector<uint8_t> enc(plain);
    encrypt_fsb_region(enc, 0, enc.size(), key);
    return enc;
}

// ---------------------------------------------------------------------------
// Bit reversal tests
// ---------------------------------------------------------------------------

TEST(FSB, BitReverseBasic) {
    EXPECT_EQ(fsb_bit_reverse(0x01u), 0x80u);
    EXPECT_EQ(fsb_bit_reverse(0x80u), 0x01u);
    EXPECT_EQ(fsb_bit_reverse(0x02u), 0x40u);
    EXPECT_EQ(fsb_bit_reverse(0x40u), 0x02u);
    EXPECT_EQ(fsb_bit_reverse(0x00u), 0x00u);
    EXPECT_EQ(fsb_bit_reverse(0xFFu), 0xFFu);
    EXPECT_EQ(fsb_bit_reverse(0xF0u), 0x0Fu);
    EXPECT_EQ(fsb_bit_reverse(0x0Fu), 0xF0u);
}

TEST(FSB, BitReverseInvolution) {
    // bit_reverse applied twice should return original value for all bytes
    for (int b = 0; b < 256; ++b) {
        EXPECT_EQ(fsb_bit_reverse(fsb_bit_reverse(static_cast<uint8_t>(b))),
                  static_cast<uint8_t>(b))
            << "bit_reverse not involutory for byte " << b;
    }
}

// ---------------------------------------------------------------------------
// Decryption tests
// ---------------------------------------------------------------------------

TEST(FSB, DecryptHeaderKnownBytes) {
    // Verified against actual LU FSB file newcontent_AFV_Streaming.fsb.
    // First 4 ciphertext bytes: EE C6 0E 00
    // Key: "1024442297"
    // Expected plaintext: 46 53 42 34 = "FSB4"
    std::string_view key = FSB_LU_KEY;  // "1024442297"

    EXPECT_EQ(fsb_bit_reverse(0xEEu) ^ static_cast<uint8_t>(key[0]), 0x46u); // 'F'
    EXPECT_EQ(fsb_bit_reverse(0xC6u) ^ static_cast<uint8_t>(key[1]), 0x53u); // 'S'
    EXPECT_EQ(fsb_bit_reverse(0x0Eu) ^ static_cast<uint8_t>(key[2]), 0x42u); // 'B'
    EXPECT_EQ(fsb_bit_reverse(0x00u) ^ static_cast<uint8_t>(key[3]), 0x34u); // '4'
}

TEST(FSB, DecryptRoundTrip) {
    // Encrypt a minimal FSB4 file (header + sample headers), then decrypt and verify.
    const std::string_view key = "TESTKEY";
    // shdrsize=0 means no sample headers — only the 48-byte main header is encrypted.
    auto plain = make_fsb4_header(0, 0, 10000, 0xDEADBEEFu, 0xCAFEBABEu);
    auto enc = encrypt_fsb4_file(plain, key);

    // Magic should be scrambled after encryption
    EXPECT_NE(enc[0], 'F');

    // Decrypt in-place
    std::vector<uint8_t> dec(enc);
    bool ok = fsb_decrypt(dec, key);
    EXPECT_TRUE(ok);
    EXPECT_EQ(dec[0], 'F');
    EXPECT_EQ(dec[1], 'S');
    EXPECT_EQ(dec[2], 'B');
    EXPECT_EQ(dec[3], '4');
}

TEST(FSB, DecryptDecryptsEntireFile) {
    // The cipher covers the ENTIRE file — headers AND audio sample data.
    const std::string_view key = "TESTKEY";
    auto plain = make_fsb4_header(0, 0, 16, 0, 0);  // shdrsize=0, datasize=16
    // Append 16 bytes of "audio data"
    for (int i = 0; i < 16; ++i) plain.push_back(static_cast<uint8_t>(i + 1));
    auto enc = encrypt_fsb4_file(plain, key);

    std::vector<uint8_t> dec(enc);
    fsb_decrypt(dec, key);

    // Entire file should be restored to plaintext
    for (size_t i = 0; i < dec.size(); ++i) {
        EXPECT_EQ(dec[i], plain[i]) << "byte " << i << " not correctly decrypted";
    }
}

// ---------------------------------------------------------------------------
// Bank checksum extraction
// ---------------------------------------------------------------------------

TEST(FSB, ReadBankChecksumsFromDecryptedHeader) {
    const uint32_t ck0 = 0x44781062u;  // From newcontent_AFV_Streaming.fev bank
    const uint32_t ck1 = 0x469097CEu;
    auto hdr = make_fsb4_header(6, 496, 25332960, ck0, ck1);

    auto result = fsb_read_bank_checksums(hdr);
    EXPECT_EQ(result[0], ck0);
    EXPECT_EQ(result[1], ck1);
}

TEST(FSB, ReadBankChecksumsRejectsNonFSB4) {
    // If magic isn't FSB4, returns {0, 0}
    auto hdr = make_fsb4_header(0, 0, 0, 0xDEADu, 0xBEEFu);
    hdr[0] = 'X';  // corrupt magic

    auto result = fsb_read_bank_checksums(hdr);
    EXPECT_EQ(result[0], 0u);
    EXPECT_EQ(result[1], 0u);
}

TEST(FSB, ReadBankChecksumsTooShort) {
    std::vector<uint8_t> short_hdr = {0x46, 0x53, 0x42, 0x34};  // just "FSB4"
    auto result = fsb_read_bank_checksums(short_hdr);
    EXPECT_EQ(result[0], 0u);
    EXPECT_EQ(result[1], 0u);
}

TEST(FSB, ExtractBankChecksumsFromEncryptedData) {
    // Build a plaintext header, encrypt it, then verify extraction decrypts and reads correctly.
    // Use shdrsize=0 so the encrypted file is just 48 bytes (checksums in main header only).
    const std::string_view key = "1234567890";
    const uint32_t ck0 = 0xAABBCCDDu;
    const uint32_t ck1 = 0x11223344u;
    auto plain = make_fsb4_header(0, 0, 50000, ck0, ck1);
    auto enc = encrypt_fsb4_file(plain, key);

    auto result = fsb_extract_bank_checksums(enc, key);
    EXPECT_EQ(result[0], ck0);
    EXPECT_EQ(result[1], ck1);
}

TEST(FSB, ExtractBankChecksumsFromAlreadyDecryptedData) {
    // If the data is already decrypted (starts with FSB4 magic), no decryption is applied.
    const uint32_t ck0 = 0x12345678u;
    const uint32_t ck1 = 0x9ABCDEFu;
    auto plain = make_fsb4_header(5, 400, 20000, ck0, ck1);

    auto result = fsb_extract_bank_checksums(plain, FSB_LU_KEY);
    EXPECT_EQ(result[0], ck0);
    EXPECT_EQ(result[1], ck1);
}

// ---------------------------------------------------------------------------
// FEV bank checksum verification
// ---------------------------------------------------------------------------

TEST(FSB, FevVerifyBankChecksumMatch) {
    const uint32_t ck0 = 0x44781062u;
    const uint32_t ck1 = 0x469097CEu;

    FevBank bank;
    bank.fsb_checksum[0] = ck0;
    bank.fsb_checksum[1] = ck1;
    bank.name = "TestBank";

    auto hdr = make_fsb4_header(6, 496, 25332960, ck0, ck1);

    EXPECT_TRUE(fev_verify_bank_checksum(bank, hdr));
}

TEST(FSB, FevVerifyBankChecksumMismatch) {
    FevBank bank;
    bank.fsb_checksum[0] = 0xDEADBEEFu;
    bank.fsb_checksum[1] = 0xCAFEBABEu;
    bank.name = "WrongBank";

    // FSB has different checksums
    auto hdr = make_fsb4_header(6, 496, 25332960, 0x11111111u, 0x22222222u);

    EXPECT_FALSE(fev_verify_bank_checksum(bank, hdr));
}

TEST(FSB, FevVerifyBankChecksumOnlyOneMismatches) {
    const uint32_t ck0 = 0xAABBCCDDu;
    const uint32_t ck1 = 0x11223344u;

    FevBank bank;
    bank.fsb_checksum[0] = ck0;
    bank.fsb_checksum[1] = ck1;

    // ck0 matches but ck1 does not
    auto hdr = make_fsb4_header(5, 400, 20000, ck0, 0xFFFFFFFFu);
    EXPECT_FALSE(fev_verify_bank_checksum(bank, hdr));

    // ck1 matches but ck0 does not
    auto hdr2 = make_fsb4_header(5, 400, 20000, 0xFFFFFFFFu, ck1);
    EXPECT_FALSE(fev_verify_bank_checksum(bank, hdr2));

    // both match
    auto hdr3 = make_fsb4_header(5, 400, 20000, ck0, ck1);
    EXPECT_TRUE(fev_verify_bank_checksum(bank, hdr3));
}

// ---------------------------------------------------------------------------
// Full FSB4 parse
// ---------------------------------------------------------------------------

TEST(FSB, ParseDecryptedFSB4Header) {
    // Build a minimal FSB4 file with 2 sample headers
    std::vector<uint8_t> data;
    auto append_u32 = [&](uint32_t v) {
        uint8_t buf[4]; std::memcpy(buf, &v, 4);
        data.insert(data.end(), buf, buf+4);
    };
    auto append_u16 = [&](uint16_t v) {
        uint8_t buf[2]; std::memcpy(buf, &v, 2);
        data.insert(data.end(), buf, buf+2);
    };
    auto append_f32 = [&](float v) {
        uint8_t buf[4]; std::memcpy(buf, &v, 4);
        data.insert(data.end(), buf, buf+4);
    };
    auto append_zeros = [&](size_t n) {
        data.insert(data.end(), n, 0);
    };
    auto append_name = [&](const char* name) {
        // 30-byte null-padded name field
        size_t start = data.size();
        data.insert(data.end(), name, name + std::min((size_t)29, strlen(name)));
        while (data.size() - start < 30) data.push_back(0);
    };

    // FSB4 header (48 bytes): 8 known u32 fields (32 bytes) + 16 bytes unknown metadata
    data.insert(data.end(), {'F','S','B','4'});
    append_u32(2);           // num_samples
    append_u32(160);         // sample_header_size = 2 × 80
    append_u32(44100 * 4);   // data_size (arbitrary)
    append_u32(0x00040000);  // version
    append_u32(0x44);        // mode
    append_u32(0xDEADBEEF);  // bank_checksums[0]
    append_u32(0xCAFEBABE);  // bank_checksums[1]
    append_zeros(16);        // bytes 32-47: additional header metadata (not yet RE'd)

    // Sample 1 (80 bytes)
    append_u16(80);           // header_size
    append_name("Explosion");
    append_u32(44100 * 2);    // length_samples
    append_u32(8000);         // compressed_size
    append_u32(0);            // loop_start
    append_u32(0xFFFFFFFF);   // loop_end
    append_u32(0x02);         // mode (FMOD_LOOP_OFF)
    append_u32(44100);        // default_freq
    append_u16(255);          // default_vol
    append_u16(128);          // default_pan
    append_u16(128);          // default_pri
    append_u16(1);            // num_channels
    append_f32(1.0f);         // min_distance
    append_f32(1000.0f);      // max_distance
    append_u32(100);          // var_freq
    append_u16(0);            // var_vol
    append_u16(0);            // var_pan

    // Sample 2 (80 bytes)
    append_u16(80);
    append_name("Ambient_Loop");
    append_u32(44100 * 10);
    append_u32(32768);
    append_u32(0);
    append_u32(44100 * 10 - 1);
    append_u32(0x02);
    append_u32(22050);
    append_u16(200);
    append_u16(128);
    append_u16(64);
    append_u16(2);
    append_f32(0.5f);
    append_f32(500.0f);
    append_u32(105);
    append_u16(5);
    append_u16(10);

    FsbFile fsb = fsb_parse(data);

    EXPECT_EQ(fsb.magic, FSB4_MAGIC);
    EXPECT_EQ(fsb.num_samples, 2u);
    EXPECT_EQ(fsb.sample_header_size, 160u);
    EXPECT_EQ(fsb.version, 0x00040000u);
    EXPECT_EQ(fsb.bank_checksums[0], 0xDEADBEEFu);
    EXPECT_EQ(fsb.bank_checksums[1], 0xCAFEBABEu);
    EXPECT_EQ(fsb.data_offset, 48u + 160u);

    ASSERT_EQ(fsb.samples.size(), 2u);

    EXPECT_EQ(fsb.samples[0].name, "Explosion");
    EXPECT_EQ(fsb.samples[0].default_freq, 44100u);
    EXPECT_EQ(fsb.samples[0].num_channels, 1u);
    // default_vol raw=255 → normalized 255/255.0 = 1.0
    EXPECT_FLOAT_EQ(fsb.samples[0].default_vol, 1.0f);
    // default_pan raw=128 → normalized 128-128 = 0 (center)
    EXPECT_EQ(fsb.samples[0].default_pan, static_cast<int16_t>(0));
    EXPECT_FLOAT_EQ(fsb.samples[0].min_distance, 1.0f);
    EXPECT_FLOAT_EQ(fsb.samples[0].max_distance, 1000.0f);
    EXPECT_EQ(fsb.samples[0].var_freq, 100u);
    EXPECT_EQ(fsb.samples[0].var_vol, 0u);
    EXPECT_EQ(fsb.samples[0].var_pan, 0u);

    EXPECT_EQ(fsb.samples[1].name, "Ambient_Loop");
    EXPECT_EQ(fsb.samples[1].default_freq, 22050u);
    EXPECT_EQ(fsb.samples[1].num_channels, 2u);
    // default_vol raw=200 → normalized 200/255.0 ≈ 0.7843
    EXPECT_NEAR(fsb.samples[1].default_vol, 200.0f / 255.0f, 1e-5f);
    // default_pan raw=128 → normalized 128-128 = 0 (center)
    EXPECT_EQ(fsb.samples[1].default_pan, static_cast<int16_t>(0));
    EXPECT_FLOAT_EQ(fsb.samples[1].min_distance, 0.5f);
    EXPECT_FLOAT_EQ(fsb.samples[1].max_distance, 500.0f);
    EXPECT_EQ(fsb.samples[1].var_freq, 105u);
    EXPECT_EQ(fsb.samples[1].var_vol, 5u);
    EXPECT_EQ(fsb.samples[1].var_pan, 10u);
}

TEST(FSB, DecryptIncludesSampleHeaders) {
    // Verify that fsb_decrypt also decrypts sample headers (bytes 48..48+shdrsize).
    // Build a plaintext FSB4 with one sample header (80 bytes), then encrypt the whole
    // header+sample region, decrypt it, and check that the sample name is recovered.
    const std::string_view key = "TESTKEY";

    std::vector<uint8_t> plain;
    auto append_u32 = [&](uint32_t v) {
        uint8_t buf[4]; std::memcpy(buf, &v, 4);
        plain.insert(plain.end(), buf, buf+4);
    };
    auto append_u16 = [&](uint16_t v) {
        uint8_t buf[2]; std::memcpy(buf, &v, 2);
        plain.insert(plain.end(), buf, buf+2);
    };

    // FSB4 main header (48 bytes): magic + 11 u32 fields (bytes 32-47 are padding zeros)
    plain.insert(plain.end(), {'F','S','B','4'});
    append_u32(1);    // num_samples
    append_u32(80);   // shdrsize = 1 × 80
    append_u32(1000); // datasize
    append_u32(0x00040000u); // version
    append_u32(0u);   // mode
    append_u32(0u);   // ck0
    append_u32(0u);   // ck1
    // Padding: bytes 32-47 (4 u32 zeros to reach 48-byte header)
    append_u32(0u); append_u32(0u); append_u32(0u); append_u32(0u);

    // Sample header (80 bytes)
    append_u16(80);   // header_size
    // Name: 30 bytes null-padded
    const char* name = "TestSample";
    plain.insert(plain.end(), name, name + 10);
    plain.insert(plain.end(), 20, 0);  // pad to 30 bytes
    // Remaining 78 - 32 = 48 bytes of fields
    for (int i = 0; i < 12; ++i) append_u32(0u);

    // Encrypt header + sample headers
    auto enc = encrypt_fsb4_file(plain, key);

    // Sample name should be unreadable before decryption
    std::string name_enc(enc.begin() + 50, enc.begin() + 60);
    EXPECT_NE(name_enc, "TestSample");

    // After decryption, sample name should be readable
    fsb_decrypt(enc, key);
    std::string name_dec(enc.begin() + 50, enc.begin() + 60);
    EXPECT_EQ(name_dec, "TestSample");
}

TEST(FSB, ParseRejectsEncryptedData) {
    // Encrypted files should throw after failing magic check
    const std::string_view key = "TESTKEY";
    auto plain = make_fsb4_header(0, 0, 0, 0, 0);
    auto enc = encrypt_fsb4_file(plain, key);

    EXPECT_THROW(fsb_parse(enc), FsbError);
}

TEST(FSB, ParseSetsEncryptedFlag) {
    // Verify the error message mentions "encrypted" for bad magic
    std::vector<uint8_t> garbage(48, 0xAA);  // not FSB4/FSB5 magic
    try {
        fsb_parse(garbage);
        FAIL() << "Expected FsbError";
    } catch (const FsbError& e) {
        std::string msg(e.what());
        EXPECT_NE(msg.find("encrypted"), std::string::npos);
    }
}

// ---------------------------------------------------------------------------
// Writer / round-trip
// ---------------------------------------------------------------------------

namespace {

// Build a complete minimal decrypted FSB4 file: 48-byte header, one 80-byte sample
// header, `header_padding` zero bytes, then `audio` bytes. Fields are chosen so the
// header math is self-consistent (sample_header_size = 80 + header_padding).
std::vector<uint8_t> build_fsb4_file(const std::string& sample_name,
                                      uint32_t compressed_size,
                                      const std::vector<uint8_t>& audio,
                                      size_t header_padding = 0) {
    std::vector<uint8_t> data;
    auto u32 = [&](uint32_t v) { uint8_t b[4]; std::memcpy(b,&v,4); data.insert(data.end(),b,b+4); };
    auto u16 = [&](uint16_t v) { uint8_t b[2]; std::memcpy(b,&v,2); data.insert(data.end(),b,b+2); };
    auto f32 = [&](float v) { uint8_t b[4]; std::memcpy(b,&v,4); data.insert(data.end(),b,b+4); };

    data.insert(data.end(), {'F','S','B','4'});
    u32(1);                                            // num_samples
    u32(static_cast<uint32_t>(80 + header_padding));   // sample_header_size
    u32(static_cast<uint32_t>(audio.size()));          // data_size
    u32(0x00040000u);                                  // version
    u32(0x44u);                                        // mode
    u32(0x11111111u);                                  // bank_checksums[0]
    u32(0x22222222u);                                  // bank_checksums[1]
    for (int i = 0; i < 16; ++i) data.push_back(static_cast<uint8_t>(0xA0 + i)); // header_reserved

    // Sample header (80 bytes base)
    u16(80);
    { // 30-byte name field: name then zero padding (or exactly 30 bytes, no NUL)
      size_t start = data.size();
      for (char c : sample_name) { if (data.size() - start < 30) data.push_back(static_cast<uint8_t>(c)); }
      while (data.size() - start < 30) data.push_back(0);
    }
    u32(44100);       // length_samples
    u32(compressed_size);
    u32(0);           // loop_start
    u32(0xFFFFFFFF);  // loop_end
    u32(0x02);        // mode
    u32(44100);       // default_freq
    u16(255);         // default_vol raw
    u16(128);         // default_pan raw (center)
    u16(128);         // default_pri
    u16(1);           // num_channels
    f32(1.0f);        // min_distance
    f32(100.0f);      // max_distance
    u32(100);         // var_freq
    u16(0);           // var_vol
    u16(0);           // var_pan

    data.insert(data.end(), header_padding, 0);        // sample-header padding gap
    data.insert(data.end(), audio.begin(), audio.end());
    return data;
}

} // namespace

TEST(FSB, WriteRoundTripsSimpleFile) {
    std::vector<uint8_t> audio = {0xFF, 0xFB, 0x90, 0x00, 0x11, 0x22, 0x33, 0x44};
    auto data = build_fsb4_file("hit.wav", static_cast<uint32_t>(audio.size()), audio);
    auto fsb = fsb_parse(data);
    auto out = fsb_write(fsb, data);
    EXPECT_EQ(out, data);
}

TEST(FSB, WriteRoundTripsHeaderPaddingGap) {
    // A real, occasionally-present 16-byte zero gap between the sample header and audio.
    std::vector<uint8_t> audio = {0xAA, 0xBB, 0xCC, 0xDD};
    auto data = build_fsb4_file("loop.wav", static_cast<uint32_t>(audio.size()), audio,
                                /*header_padding=*/16);
    auto fsb = fsb_parse(data);
    ASSERT_EQ(fsb.sample_header_padding.size(), 16u);
    EXPECT_EQ(fsb_header_padding(2 * 80), 16u);  // 48 + 160 is 16 short of a multiple of 32
    EXPECT_EQ(fsb_header_padding(3 * 80), 0u);
    auto out = fsb_write(fsb, data);
    EXPECT_EQ(out, data);
}

TEST(FSB, ParseHandlesExactly30ByteNameWithoutNul) {
    // A 30-character name fills the field with NO NUL terminator — the reader must
    // bound the name to 30 bytes rather than reading into the next field.
    const std::string name30 = "GF_Gorilla_Breathing_Mad_1.wav"; // exactly 30 chars
    ASSERT_EQ(name30.size(), 30u);
    std::vector<uint8_t> audio = {0x01, 0x02, 0x03, 0x04};
    auto data = build_fsb4_file(name30, static_cast<uint32_t>(audio.size()), audio);
    auto fsb = fsb_parse(data);
    ASSERT_EQ(fsb.samples.size(), 1u);
    EXPECT_EQ(fsb.samples[0].name, name30);
    // And it must round-trip byte-identically.
    auto out = fsb_write(fsb, data);
    EXPECT_EQ(out, data);
}

TEST(FSB, WriteRejectsAudioBeyondBuffer) {
    std::vector<uint8_t> audio = {0x01, 0x02, 0x03, 0x04};
    auto data = build_fsb4_file("x.wav", 4, audio);
    auto fsb = fsb_parse(data);
    // Truncate the original buffer so the audio region no longer fits.
    std::span<const uint8_t> truncated(data.data(), data.size() - 2);
    EXPECT_THROW(fsb_write(fsb, truncated), FsbError);
}

TEST(FSB, EncryptIsInverseOfDecrypt) {
    // fsb_encrypt then fsb_decrypt must reproduce the original plaintext, and the two
    // are genuinely different operations (encrypt output != a second decrypt).
    std::vector<uint8_t> audio;
    for (int i = 0; i < 40; ++i) audio.push_back(static_cast<uint8_t>(i * 7 + 3));
    auto plain = build_fsb4_file("snd.wav", static_cast<uint32_t>(audio.size()), audio);

    auto enc = fsb_encrypt(plain);
    EXPECT_NE(enc, plain);
    EXPECT_NE(enc[0], 'F'); // magic scrambled

    std::vector<uint8_t> dec(enc);
    ASSERT_TRUE(fsb_decrypt(dec));
    EXPECT_EQ(dec, plain);
}

// ---------------------------------------------------------------------------
// Header checksums (fsb_bank_checksum, fsb_header_md5)
// ---------------------------------------------------------------------------

TEST(FSB, Md5KnownDigest) {
    const std::string abc = "abc";
    auto d = Md5::of(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(abc.data()), abc.size()));
    const uint8_t want[16] = {0x90, 0x01, 0x50, 0x98, 0x3c, 0xd2, 0x4f, 0xb0,
                              0xd6, 0x96, 0x3f, 0x7d, 0x28, 0xe1, 0x7f, 0x72};
    EXPECT_EQ(0, memcmp(d.data(), want, 16));
    // Fed in pieces across the 64-byte block boundary, the same digest as in one go.
    std::string long_text(150, 'x');
    Md5 parts;
    parts.update(std::string_view(long_text).substr(0, 63));
    parts.update(std::string_view(long_text).substr(63));
    auto whole = Md5::of(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(long_text.data()), long_text.size()));
    EXPECT_EQ(parts.finish(), whole);
}

TEST(FSB, SampleNameDropsFoldersAndExtension) {
    EXPECT_EQ(fsb_sample_name("ambience/ambience_racing/waterfall_01.aif"), "waterfall_01");
    EXPECT_EQ(fsb_sample_name("Z:\\lwo\\Source\\a.b.wav"), "a.b");
    EXPECT_EQ(fsb_sample_name("noext"), "noext");
}

TEST(FSB, BankChecksumIsMd5OfSampleNames) {
    // Values Designer 4.32.09 wrote: the 1.10.64 Ambience_Racing_Non-Streaming bank
    // (one sample), and the same project built with the file renamed.
    std::vector<std::string> a = {"ambience/ambience_racing/waterfall_01.aif"};
    std::vector<std::string> b = {"ambience/ambience_racing/waterfall_02.aif"};
    EXPECT_EQ(fsb_bank_checksum(a), (std::array<uint32_t, 2>{0xc5bc89a6u, 0x50e763d1u}));
    EXPECT_EQ(fsb_bank_checksum(b), (std::array<uint32_t, 2>{0x2f6567b5u, 0x5daa4558u}));
}

TEST(FSB, HeaderMd5CoversSampleHeadersThenHeader) {
    FsbFile fsb;
    fsb.magic = FSB4_MAGIC;
    fsb.num_samples = 1;
    fsb.sample_header_size = 80;
    fsb.data_size = 32;
    fsb.version = 0x00040000;
    fsb.bank_checksums = {1, 2};
    fsb.header_reserved.fill(0xAB);
    FsbSampleHeader s;
    s.name = "x";
    s.length_samples = 1152;
    s.compressed_size = 32;
    fsb.samples.push_back(s);
    fsb.data_offset = 48 + 80;
    std::vector<uint8_t> audio(48 + 80 + 32, 0);
    auto bytes = fsb_write(fsb, audio);
    // The digest leaves out the checksum fields (zeroed) and the audio.
    std::vector<uint8_t> input(bytes.begin() + 48, bytes.begin() + 128);
    std::vector<uint8_t> header(bytes.begin(), bytes.begin() + 48);
    std::fill(header.begin() + 24, header.end(), 0);
    input.insert(input.end(), header.begin(), header.end());
    EXPECT_EQ(fsb_header_md5(fsb), Md5::of(input));
    fsb.bank_checksums = {7, 8};   // checksum fields do not feed the digest
    EXPECT_EQ(fsb_header_md5(fsb), Md5::of(input));
}

TEST(FSB, SampleBuiltFromFile) {
    FsbSampleHeader h;
    h.name = "GF_Ninja_Detector_Motor_Hack_";   // 29 characters
    EXPECT_TRUE(fsb_sample_built_from(h, "ambience/gnarled forest/GF_Ninja_Detector_Motor_Hack_1.wav"));
    EXPECT_FALSE(fsb_sample_built_from(h, "ambience/gnarled forest/crow_1.wav"));
    h.name = "AG - Wisp Interact 1.wav";        // older Designer: extension kept
    EXPECT_TRUE(fsb_sample_built_from(h, "ambience\\avant gardens\\ag - wisp interact 1.wav"));
}

TEST(FSB, SourceFromLoopPointsAndLength) {
    // Values from fmod_designercl.exe 4.32.09 builds of a 141,700-frame 48 kHz WAV.
    FsbSampleHeader s;
    s.mode = 0x200;   // MPEG
    s.default_freq = 48000;
    s.length_samples = 142848;   // padded to whole MP2 frames
    // One-shot, no loop region: loop_end is the source's last frame.
    s.loop_end = 141699;
    auto a = fsb_source(s, 2952);
    EXPECT_EQ(a.frames, 141700u);
    EXPECT_FALSE(a.has_loop);
    // One-shot with a region 115..141000: kept as it is; the length comes from length_ms.
    s.loop_start = 115;
    s.loop_end = 141000;
    a = fsb_source(s, 2952);
    EXPECT_TRUE(a.has_loop);
    EXPECT_EQ(a.loop_start, 115u);
    EXPECT_EQ(a.loop_end, 141000u);
    EXPECT_GE(a.frames, 141697u);
    EXPECT_LE(a.frames, 141743u);
    // Looping, no region: 0..length_samples-1 whatever the source length.
    s.loop_start = 0;
    s.loop_end = 142847;
    a = fsb_source(s, 2952, true);
    EXPECT_EQ(a.frames, 141697u);
    EXPECT_FALSE(a.has_loop);
    // Same bank values with no looping sound known: the end can't be the source's.
    a = fsb_source(s, 2952);
    EXPECT_EQ(a.frames, 141697u);
    EXPECT_FALSE(a.has_loop);
    // Looping with a region (built as 115..141000 -> 116..142142): the source
    // points found scale back to the bank's.
    s.loop_start = 116;
    s.loop_end = 142142;
    a = fsb_source(s, 2952, true);
    ASSERT_TRUE(a.has_loop);
    EXPECT_EQ(std::llround(double(a.loop_start) * 142848 / a.frames), 116);
    EXPECT_EQ(std::llround(double(a.loop_end) * 142848 / a.frames), 142142);
    // Interactive music (no length_ms), one-shot: loop_end + 1.
    s.default_freq = 44100;
    s.length_samples = 839808;
    s.loop_start = 0;
    s.loop_end = 838999;
    EXPECT_EQ(fsb_source(s).frames, 839000u);
    EXPECT_EQ(fsb_source(s, 19024).frames, 839000u);
}

// fsb_replace_samples: the shipped audio goes back in, the project's settings stay.
// Banks built with Designer 4.28.00
TEST(FSB, BankChecksumOfDesigner428) {
    auto bytes = [](std::array<uint32_t, 2> c) {
        char out[17];
        snprintf(out, sizeof(out), "%02x%02x%02x%02x%02x%02x%02x%02x", c[0] & 255, c[0] >> 8 & 255, c[0] >> 16 & 255, c[0] >> 24, c[1] & 255, c[1] >> 8 & 255, c[1] >> 16 & 255, c[1] >> 24);
        return std::string(out);
    };
    EXPECT_EQ(bytes(fsb_bank_checksum_428(std::vector<FsbNamedMode>{{"media/a.ogg", 0x4042a00}})), "1afc5498125d50b3");
    EXPECT_EQ(bytes(fsb_bank_checksum_428(std::vector<FsbNamedMode>{{"D:\\x\\interactive_music_6channel.ogg", 0x4042a00}})), "73b5c5de309ebcf1");
    // One of LU's own
    EXPECT_EQ(bytes(fsb_bank_checksum_428(std::vector<FsbNamedMode>{{"TEST_music_TEST.wav", 0x42240}})), "13ce3d3d8a768839");
}

TEST(FSB, ReplaceSamplesPutsOriginalAudioBack) {
    std::vector<uint8_t> built_audio(40, 0x11);   // "re-encoded": 40 bytes, pads to 64
    built_audio.resize(64, 0);
    auto built_bytes = build_fsb4_file("hit", 40, built_audio);
    auto built = fsb_parse(built_bytes);
    built.samples[0].default_vol = 0.5f;          // a project setting
    built.header_reserved = fsb_header_md5(built);
    built_bytes = fsb_write(built, built_bytes);
    built = fsb_parse(built_bytes);

    FsbSampleReplacement r;
    r.header = built.samples[0];
    r.header.name = "other";
    r.header.length_samples = 1152;
    r.header.compressed_size = 7;
    r.header.loop_end = 1151;
    r.header.default_freq = 22050;
    r.header.default_vol = 1.0f;
    r.audio = {1, 2, 3, 4, 5, 6, 7};
    auto out_bytes = fsb_replace_samples(built, built_bytes, {r});
    auto out = fsb_parse(out_bytes);
    ASSERT_EQ(out.samples.size(), 1u);
    EXPECT_EQ(out.samples[0].name, "hit");                 // built name kept
    EXPECT_NEAR(out.samples[0].default_vol, 0.5f, 0.01f);  // project setting kept
    EXPECT_EQ(out.samples[0].compressed_size, 7u);
    EXPECT_EQ(out.samples[0].length_samples, 1152u);
    EXPECT_EQ(out.samples[0].loop_end, 1151u);
    EXPECT_EQ(out.samples[0].default_freq, 22050u);
    EXPECT_EQ(out.data_size, 32u);
    EXPECT_EQ(out.bank_checksums, built.bank_checksums);
    EXPECT_EQ(out.header_reserved, fsb_header_md5(out));
    auto d = fsb_sample_data(out, out_bytes, 0);
    EXPECT_EQ(std::vector<uint8_t>(d.begin(), d.end()), r.audio);

    // No replacement: the bank comes back unchanged.
    EXPECT_EQ(fsb_replace_samples(built, built_bytes, {std::nullopt}), built_bytes);

    r.header.mode = (r.header.mode & ~0x7u) | 0x2u ^ 0x3u;  // another loop mode
    EXPECT_THROW(fsb_replace_samples(built, built_bytes, {r}), FsbError);
}
