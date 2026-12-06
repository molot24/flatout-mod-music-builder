#include "audio_convert.hpp"

#define DR_MP3_IMPLEMENTATION
#include "third_party/dr_libs/dr_mp3.h"

#define DR_WAV_IMPLEMENTATION
#include "third_party/dr_libs/dr_wav.h"

#define DR_FLAC_IMPLEMENTATION
#include "third_party/dr_libs/dr_flac.h"

#include <ogg/ogg.h>
#include <vorbis/vorbisenc.h>

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

static bool readFileBytes(const fs::path& p, std::vector<uint8_t>& out, std::wstring& outErr) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) {
        outErr = L"Не удалось открыть файл: " + p.filename().wstring();
        return false;
    }
    std::streamsize sz = ifs.tellg();
    if (sz <= 0) {
        outErr = L"Пустой файл: " + p.filename().wstring();
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    out.resize((size_t)sz);
    if (!ifs.read(reinterpret_cast<char*>(out.data()), sz)) {
        outErr = L"Ошибка чтения файла: " + p.filename().wstring();
        return false;
    }
    return true;
}

static bool decodeAudioToFloatPcm(
    const fs::path& src,
    std::vector<float>& outPcm,
    uint32_t& outChannels,
    uint32_t& outSampleRate,
    std::wstring& outErr
) {
    std::vector<uint8_t> bytes;
    if (!readFileBytes(src, bytes, outErr)) return false;

    std::wstring ext = src.extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);

    if (ext == L".mp3") {
        drmp3_config cfg{};
        drmp3_uint64 frames = 0;
        float* decoded = drmp3_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &cfg, &frames, nullptr);
        if (!decoded || frames == 0 || cfg.channels == 0) {
            if (decoded) drmp3_free(decoded, nullptr);
            outErr = L"Ошибка декодирования MP3: " + src.filename().wstring();
            return false;
        }
        outChannels = cfg.channels;
        outSampleRate = cfg.sampleRate;
        outPcm.assign(decoded, decoded + (size_t)frames * cfg.channels);
        drmp3_free(decoded, nullptr);
        return true;
    }

    if (ext == L".wav") {
        unsigned int channels = 0, sampleRate = 0;
        drwav_uint64 frames = 0;
        float* decoded = drwav_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &channels, &sampleRate, &frames, nullptr);
        if (!decoded || frames == 0 || channels == 0) {
            if (decoded) drwav_free(decoded, nullptr);
            outErr = L"Ошибка декодирования WAV: " + src.filename().wstring();
            return false;
        }
        outChannels = channels;
        outSampleRate = sampleRate;
        outPcm.assign(decoded, decoded + (size_t)frames * channels);
        drwav_free(decoded, nullptr);
        return true;
    }

    if (ext == L".flac") {
        unsigned int channels = 0, sampleRate = 0;
        drflac_uint64 frames = 0;
        float* decoded = drflac_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &channels, &sampleRate, &frames, nullptr);
        if (!decoded || frames == 0 || channels == 0) {
            if (decoded) drflac_free(decoded, nullptr);
            outErr = L"Ошибка декодирования FLAC: " + src.filename().wstring();
            return false;
        }
        outChannels = channels;
        outSampleRate = sampleRate;
        outPcm.assign(decoded, decoded + (size_t)frames * channels);
        drflac_free(decoded, nullptr);
        return true;
    }

    outErr = L"Неподдерживаемый формат для встроенного декодера: " + ext;
    return false;
}

static void downmixToStereoIfNeeded(std::vector<float>& pcm, uint32_t& channels) {
    if (channels <= 2) return;
    size_t frames = pcm.size() / channels;
    std::vector<float> stereo(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        stereo[i * 2] = pcm[i * channels];
        stereo[i * 2 + 1] = pcm[i * channels + 1];
    }
    pcm = std::move(stereo);
    channels = 2;
}

static void resampleLinearIfNeeded(std::vector<float>& pcm, uint32_t channels, uint32_t& sampleRate, uint32_t targetRate) {
    if (sampleRate == targetRate || sampleRate == 0 || pcm.empty()) return;
    size_t inFrames = pcm.size() / channels;
    if (inFrames < 2) return;

    double ratio = (double)sampleRate / (double)targetRate;
    size_t outFrames = (size_t)((double)inFrames / ratio);
    if (outFrames == 0) return;

    std::vector<float> out(outFrames * channels);
    for (size_t i = 0; i < outFrames; ++i) {
        double srcPos = (double)i * ratio;
        size_t idx0 = (size_t)srcPos;
        size_t idx1 = std::min(idx0 + 1, inFrames - 1);
        float frac = (float)(srcPos - (double)idx0);
        for (uint32_t c = 0; c < channels; ++c) {
            float s0 = pcm[idx0 * channels + c];
            float s1 = pcm[idx1 * channels + c];
            out[i * channels + c] = s0 + (s1 - s0) * frac;
        }
    }
    pcm = std::move(out);
    sampleRate = targetRate;
}

static bool writeOggPage(std::ofstream& ofs, ogg_page& og) {
    ofs.write(reinterpret_cast<const char*>(og.header), og.header_len);
    ofs.write(reinterpret_cast<const char*>(og.body), og.body_len);
    return ofs.good();
}

bool convertNativeToOgg(
    const fs::path& src,
    const fs::path& dst,
    const std::string& artist,
    const std::string& song,
    std::wstring& outErr
) {
    std::vector<float> pcm;
    uint32_t channels = 0;
    uint32_t sampleRate = 0;
    if (!decodeAudioToFloatPcm(src, pcm, channels, sampleRate, outErr)) {
        return false;
    }

    downmixToStereoIfNeeded(pcm, channels);
    resampleLinearIfNeeded(pcm, channels, sampleRate, 44100);

    std::ofstream ofs(dst, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        outErr = L"Не удалось создать выходной файл: " + dst.filename().wstring();
        return false;
    }

    ogg_stream_state os{};
    ogg_page og{};
    ogg_packet op{};
    vorbis_info vi{};
    vorbis_comment vc{};
    vorbis_dsp_state vd{};
    vorbis_block vb{};

    vorbis_info_init(&vi);
    if (vorbis_encode_init_vbr(&vi, (long)channels, (long)sampleRate, 0.5f) != 0) {
        vorbis_info_clear(&vi);
        outErr = L"Ошибка инициализации Vorbis-кодера для: " + src.filename().wstring();
        return false;
    }

    vorbis_comment_init(&vc);
    vorbis_comment_add_tag(&vc, "ENCODER", "FlatOut Music Mod Builder");
    if (!artist.empty()) vorbis_comment_add_tag(&vc, "ARTIST", artist.c_str());
    if (!song.empty()) vorbis_comment_add_tag(&vc, "TITLE", song.c_str());

    vorbis_analysis_init(&vd, &vi);
    vorbis_block_init(&vd, &vb);

    static unsigned int serialCounter = 1;
    ogg_stream_init(&os, (int)(std::time(nullptr) ^ (serialCounter++ * 2654435761u)));

    ogg_packet header{}, headerComm{}, headerCode{};
    vorbis_analysis_headerout(&vd, &vc, &header, &headerComm, &headerCode);
    ogg_stream_packetin(&os, &header);
    ogg_stream_packetin(&os, &headerComm);
    ogg_stream_packetin(&os, &headerCode);

    while (ogg_stream_flush(&os, &og) != 0) {
        if (!writeOggPage(ofs, og)) {
            outErr = L"Ошибка записи заголовка OGG: " + dst.filename().wstring();
            goto cleanup_fail;
        }
    }

    {
        constexpr size_t CHUNK = 4096;
        size_t totalFrames = pcm.size() / channels;
        size_t offset = 0;
        bool eos = false;

        while (!eos) {
            if (offset < totalFrames) {
                size_t n = std::min(CHUNK, totalFrames - offset);
                float** buf = vorbis_analysis_buffer(&vd, (int)n);
                for (size_t i = 0; i < n; ++i) {
                    for (uint32_t c = 0; c < channels; ++c) {
                        buf[c][i] = pcm[(offset + i) * channels + c];
                    }
                }
                vorbis_analysis_wrote(&vd, (int)n);
                offset += n;
            } else {
                vorbis_analysis_wrote(&vd, 0);
            }

            while (vorbis_analysis_blockout(&vd, &vb) == 1) {
                vorbis_analysis(&vb, nullptr);
                vorbis_bitrate_addblock(&vb);
                while (vorbis_bitrate_flushpacket(&vd, &op)) {
                    ogg_stream_packetin(&os, &op);
                    while (!eos) {
                        int res = ogg_stream_pageout(&os, &og);
                        if (res == 0) break;
                        if (!writeOggPage(ofs, og)) {
                            outErr = L"Ошибка записи данных OGG: " + dst.filename().wstring();
                            goto cleanup_fail;
                        }
                        if (ogg_page_eos(&og)) eos = true;
                    }
                }
            }
            if (offset >= totalFrames && !eos) {
                // Ensure loop terminates if stream already flushed
                while (ogg_stream_flush(&os, &og) != 0) {
                    writeOggPage(ofs, og);
                }
                break;
            }
        }
    }

    ogg_stream_clear(&os);
    vorbis_block_clear(&vb);
    vorbis_dsp_clear(&vd);
    vorbis_comment_clear(&vc);
    vorbis_info_clear(&vi);
    return ofs.good();

cleanup_fail:
    ogg_stream_clear(&os);
    vorbis_block_clear(&vb);
    vorbis_dsp_clear(&vd);
    vorbis_comment_clear(&vc);
    vorbis_info_clear(&vi);
    return false;
}
