#include "bfs_packer.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr uint32_t BFS_HASH_BUCKETS = 997; // 0x3E5
constexpr uint32_t BFS_VERSION_2004 = 0x20040505u;
constexpr uint32_t BFS_VERSION_2007 = 0x20070310u;

#pragma pack(push, 1)
struct BfsHeader {
    char bfs1[4];
    uint32_t version;
    uint32_t headerEnd;
    uint32_t numFiles;
};

struct BfsFilenameHeader {
    uint32_t length;
    uint32_t offsetTable;
    uint32_t offsetSize;
    uint32_t offsetHuffmanTree;
    uint32_t offsetHuffmanCode;
};

struct BfsFileEntry {
    uint32_t type;       // 4 = unpacked + crc32 (flags=0x04, pad=0, copies=0)
    uint32_t offset;
    uint32_t unpacked;
    uint32_t packed;
    uint32_t invCrc32;   // ~crc32
    uint16_t dirId;
    uint16_t fileId;
};
#pragma pack(pop)

static uint32_t calcCrc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t luaHash(const std::string& s) {
    uint32_t h = (uint32_t)s.size();
    uint32_t step = (h >> 5) + 1;
    for (uint32_t i = (uint32_t)s.size(); i >= step; i -= step) {
        h = h ^ ((h << 5) + (h >> 2) + (uint8_t)s[i - 1]);
    }
    return h;
}

struct HuffNode {
    HuffNode* left = nullptr;
    HuffNode* right = nullptr;
    int number = -1;
    unsigned char sign = 0;
    bool connected = false;
};

class BfsHuffman {
public:
    std::vector<std::string> strings;
    std::map<unsigned char, uint32_t> dictRev;

    void addString(const std::string& s) {
        strings.push_back(s);
    }

    void build() {
        int counts[256] = {};
        int uniqueCount = 0;
        for (const auto& s : strings) {
            for (unsigned char ch : s) {
                if (counts[ch] == 0) uniqueCount++;
                counts[ch]++;
            }
        }

        int totalNodes = std::max(1, uniqueCount * 2 - 1);
        nodes_.assign((size_t)totalNodes, HuffNode{});

        int pos = 0;
        for (int i = 0; i < 256; ++i) {
            if (counts[i] > 0) {
                nodes_[pos].sign = (unsigned char)i;
                nodes_[pos].number = counts[i];
                pos++;
            }
        }

        auto findSmallest = [&]() -> HuffNode* {
            int minVal = -1;
            int minIdx = -1;
            for (int i = 0; i < totalNodes; ++i) {
                if (nodes_[i].number > -1 && !nodes_[i].connected) {
                    if (minVal == -1 || nodes_[i].number < minVal) {
                        minVal = nodes_[i].number;
                        minIdx = i;
                    }
                }
            }
            return (minIdx >= 0) ? &nodes_[minIdx] : nullptr;
        };

        HuffNode* root = nullptr;
        while (HuffNode* one = findSmallest()) {
            one->connected = true;
            HuffNode* two = findSmallest();
            if (!two) {
                root = one;
                break;
            }
            two->connected = true;
            nodes_[pos].left = one;
            nodes_[pos].right = two;
            nodes_[pos].number = one->number + two->number;
            nodes_[pos].sign = 0;
            nodes_[pos].connected = false;
            pos++;
        }
        if (!root && pos > 0) root = &nodes_[pos - 1];
        root_ = root;
        dictRev.clear();
        if (root_) buildDictRec(root_, 1);
    }

    std::vector<int16_t> serializeTree() {
        std::vector<int16_t> buf;
        if (!root_) return buf;
        int leftCount = root_->left ? countNodes(root_->left) : 0;
        countTree(root_, leftCount + 1);
        walkTree(root_, buf);
        return buf;
    }

    std::vector<uint8_t> encryptString(const std::string& s) const {
        std::vector<uint8_t> out(1, 0);
        int currBit = 0;
        for (unsigned char c : s) {
            auto it = dictRev.find(c);
            uint32_t key = (it != dictRev.end()) ? it->second : 1;
            while (key > 1) {
                uint8_t bit = (uint8_t)(key & 1u);
                key >>= 1;
                out.back() |= (uint8_t)(bit << currBit);
                if (currBit == 7) {
                    out.push_back(0);
                    currBit = 0;
                } else {
                    currBit++;
                }
            }
        }
        return out;
    }

private:
    std::vector<HuffNode> nodes_;
    HuffNode* root_ = nullptr;

    void buildDictRec(HuffNode* node, uint32_t key) {
        if (!node) return;
        if (!node->left && !node->right) {
            uint32_t k = key;
            uint32_t k2 = 1;
            while (k > 1) {
                k2 <<= 1;
                k2 += (k & 1u);
                k >>= 1;
            }
            dictRev[node->sign] = k2;
        } else {
            buildDictRec(node->left, (key << 1) + 1);
            buildDictRec(node->right, (key << 1));
        }
    }

    int countNodes(HuffNode* node) const {
        if (!node) return 0;
        if (!node->left || !node->right) return 1;
        return countNodes(node->left) + countNodes(node->right) + 1;
    }

    void countTree(HuffNode* node, int base) {
        node->number = base;
        int left = countNodes(node->left);
        int right = countNodes(node->right);
        if (left > 1 && node->left) {
            int lr = countNodes(node->left->right);
            countTree(node->left, base - lr);
        }
        if (right > 1 && node->right) {
            int rl = countNodes(node->right->left);
            countTree(node->right, base + rl + 1);
        }
    }

    void walkTree(HuffNode* node, std::vector<int16_t>& buf) const {
        if (!node->left || !node->right) {
            buf.push_back((int16_t)(-32768 + (int)node->sign));
        } else {
            buf.push_back((int16_t)node->number);
            walkTree(node->left, buf);
            walkTree(node->right, buf);
        }
    }
};

struct PendingFile {
    fs::path diskPath;
    std::string dirStr;   // "data/music"
    std::string fileStr;  // "track_01.ogg"
    std::string fullStr;  // "data/music/track_01.ogg"
    uint32_t bucket = 0;
    std::vector<uint8_t> data;
};

static bool readAllFileBytes(const fs::path& p, std::vector<uint8_t>& out, std::wstring& outErr) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) {
        outErr = L"Failed to read file for .bfs: " + p.filename().wstring();
        return false;
    }
    std::streamsize sz = ifs.tellg();
    ifs.seekg(0, std::ios::beg);
    out.resize((size_t)std::max<std::streamsize>(0, sz));
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(out.data()), sz)) {
        outErr = L"Failed to read bytes for .bfs: " + p.filename().wstring();
        return false;
    }
    return true;
}

static bool packBfs2004bOr2007(uint32_t version, const std::vector<PendingFile>& files, const fs::path& bfsOutPath, std::wstring& outErr) {
    BfsHuffman huff;
    huff.addString("data/music");
    for (const auto& pf : files) {
        huff.addString(pf.fileStr);
    }
    huff.build();
    std::vector<int16_t> treeBuf = huff.serializeTree();

    std::map<std::string, uint16_t> strIds;
    std::vector<uint16_t> strSizes;
    std::vector<uint32_t> strOffsets;
    std::vector<uint8_t> cryptedBytes;
    strOffsets.push_back(0);

    for (size_t i = 0; i < huff.strings.size(); ++i) {
        const std::string& s = huff.strings[i];
        strIds[s] = (uint16_t)i;
        std::vector<uint8_t> enc = huff.encryptString(s);
        strSizes.push_back((uint16_t)s.size());
        cryptedBytes.insert(cryptedBytes.end(), enc.begin(), enc.end());
        strOffsets.push_back((uint32_t)cryptedBytes.size());
    }

    std::ofstream ofs(bfsOutPath, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        outErr = L"Failed to create .bfs file: " + bfsOutPath.wstring();
        return false;
    }

    BfsHeader hdr{};
    std::memcpy(hdr.bfs1, "bfs1", 4);
    hdr.version = version;
    hdr.numFiles = (uint32_t)files.size();
    ofs.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));

    uint32_t hashSize = BFS_HASH_BUCKETS;
    ofs.write(reinterpret_cast<const char*>(&hashSize), sizeof(hashSize));

    std::vector<uint32_t> hashTable(BFS_HASH_BUCKETS * 2, 0);
    std::streampos hashTablePos = ofs.tellp();
    ofs.write(reinterpret_cast<const char*>(hashTable.data()), (std::streamsize)(hashTable.size() * sizeof(uint32_t)));

    BfsFilenameHeader fnHdr{};
    uint32_t nofn = (uint32_t)huff.strings.size();
    fnHdr.offsetTable = sizeof(BfsFilenameHeader);
    fnHdr.offsetSize = fnHdr.offsetTable + nofn * 4;
    fnHdr.offsetHuffmanTree = fnHdr.offsetSize + nofn * 2;
    fnHdr.offsetHuffmanCode = fnHdr.offsetHuffmanTree + (uint32_t)(treeBuf.size() * sizeof(int16_t));
    fnHdr.length = fnHdr.offsetHuffmanCode + (uint32_t)cryptedBytes.size();

    ofs.write(reinterpret_cast<const char*>(&fnHdr), sizeof(fnHdr));
    ofs.write(reinterpret_cast<const char*>(strOffsets.data()), (std::streamsize)(nofn * sizeof(uint32_t)));
    ofs.write(reinterpret_cast<const char*>(strSizes.data()), (std::streamsize)(nofn * sizeof(uint16_t)));
    ofs.write(reinterpret_cast<const char*>(treeBuf.data()), (std::streamsize)(treeBuf.size() * sizeof(int16_t)));
    ofs.write(reinterpret_cast<const char*>(cryptedBytes.data()), (std::streamsize)cryptedBytes.size());

    std::vector<BfsFileEntry> fileEntries(files.size());
    uint32_t fileEntriesPos = (uint32_t)ofs.tellp();
    ofs.write(reinterpret_cast<const char*>(fileEntries.data()), (std::streamsize)(fileEntries.size() * sizeof(BfsFileEntry)));

    hdr.headerEnd = (uint32_t)ofs.tellp();

    uint32_t lastBucket = 0xFFFFFFFFu;
    for (size_t i = 0; i < files.size(); ++i) {
        const auto& pf = files[i];
        uint32_t dataPos = (uint32_t)ofs.tellp();
        if (!pf.data.empty()) {
            ofs.write(reinterpret_cast<const char*>(pf.data.data()), (std::streamsize)pf.data.size());
        }

        if (lastBucket != pf.bucket) {
            hashTable[pf.bucket * 2 + 0] = fileEntriesPos + (uint32_t)(i * sizeof(BfsFileEntry));
            hashTable[pf.bucket * 2 + 1] = 1;
        } else {
            hashTable[pf.bucket * 2 + 1]++;
        }
        lastBucket = pf.bucket;

        fileEntries[i].type = 4;
        fileEntries[i].offset = dataPos;
        fileEntries[i].unpacked = (uint32_t)pf.data.size();
        fileEntries[i].packed = (uint32_t)pf.data.size();
        fileEntries[i].invCrc32 = ~calcCrc32(pf.data.data(), pf.data.size());
        fileEntries[i].dirId = strIds[pf.dirStr];
        fileEntries[i].fileId = strIds[pf.fileStr];
    }

    ofs.seekp(fileEntriesPos, std::ios::beg);
    ofs.write(reinterpret_cast<const char*>(fileEntries.data()), (std::streamsize)(fileEntries.size() * sizeof(BfsFileEntry)));

    ofs.seekp(hashTablePos, std::ios::beg);
    ofs.write(reinterpret_cast<const char*>(hashTable.data()), (std::streamsize)(hashTable.size() * sizeof(uint32_t)));

    ofs.seekp(0, std::ios::beg);
    ofs.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));

    return ofs.good();
}

} // namespace

bool packMusicFolderToBfs(
    GameTarget target,
    const fs::path& outputRoot,
    const fs::path& bfsOutPath,
    std::wstring& outErr
) {
    fs::path musicDir = outputRoot / L"data" / L"music";
    std::error_code ec;
    if (!fs::is_directory(musicDir, ec)) {
        outErr = L"Music folder not found: " + musicDir.wstring();
        return false;
    }

    std::vector<PendingFile> files;
    for (const auto& entry : fs::directory_iterator(musicDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string fname = entry.path().filename().string();
        PendingFile pf;
        pf.diskPath = entry.path();
        pf.dirStr = "data/music";
        pf.fileStr = fname;
        pf.fullStr = pf.dirStr + "/" + pf.fileStr;
        pf.bucket = luaHash(pf.fullStr) % BFS_HASH_BUCKETS;
        if (!readAllFileBytes(pf.diskPath, pf.data, outErr)) {
            return false;
        }
        files.push_back(std::move(pf));
    }

    if (files.empty()) {
        outErr = L"No files found in data/music to pack into .bfs.";
        return false;
    }

    std::sort(files.begin(), files.end(), [](const PendingFile& a, const PendingFile& b) {
        if (a.bucket != b.bucket) return a.bucket < b.bucket;
        return a.fullStr < b.fullStr;
    });

    uint32_t ver = (target == GameTarget::UltimateCarnage) ? BFS_VERSION_2007 : BFS_VERSION_2004;
    return packBfs2004bOr2007(ver, files, bfsOutPath, outErr);
}
