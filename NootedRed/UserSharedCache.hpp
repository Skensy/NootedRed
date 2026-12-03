// 有读取预算的 dyld 缓存与 Mach-O 解析；仅读取当前进程，供用户态补丁共用。
#pragma once
#include <IOKit/IOTypes.h>
#include <string.h>
namespace UserSharedCache
{

    using Reader                   = int (*)(UInt64, void*, size_t);
    using ContextReader            = int (*)(void*, UInt64, void*, size_t);
    constexpr UInt64   UserLimit   = 0x0000800000000000ULL;
    constexpr UInt32   MaxTextSize = 8 * 1024 * 1024;
    struct ImageReference
    {
        const char* path;
        UInt32      size;
    };

    struct Range
    {
        UInt64 address{0}, size{0};
        bool   contains(UInt64 value, UInt64 length) const
        {
            return value >= address && value - address <= size && length <= size - (value - address);
        }
    };

    // Only directory metadata is shared between participants in one coordinated lookup.
    struct ImageDirectory
    {
        Range                 cache{};
        bool                  tableRead{false};
        const ImageReference* imageRefs{nullptr};
        UInt32                imageCount{0};
        UInt64                imageAddresses[16]{};

        bool recordImage(const char* path, UInt64 candidate, UInt64 unslid, UInt64 size, UInt64 slide)
        {
            for (UInt32 i = 0; i < imageCount; ++i) {
                const auto& ref = imageRefs[i];
                if (memcmp(path, ref.path, ref.size) != 0) { continue; }
                if (imageAddresses[i] || candidate < unslid || candidate - unslid >= size) { return false; }
                imageAddresses[i] = candidate + slide;
            }
            return true;
        }

        void selectImages(UInt64 base, const ImageReference* refs, UInt32 count)
        {
            bool reusable = tableRead && cache.address == base && refs && imageRefs && count <= 16 && imageCount <= 16;
            // A missing member of the old selection must not reject a different subset.
            for (UInt32 j = 0; reusable && j < imageCount; ++j) { reusable = imageAddresses[j] != 0; }
            for (UInt32 i = 0; reusable && i < count; ++i) {
                if (!refs[i].path || refs[i].size == 0 || refs[i].size > 256) { reusable = false; break; }
                bool found = false;
                for (UInt32 j = 0; j < imageCount; ++j) {
                    if (refs[i].size == imageRefs[j].size
                        && memcmp(refs[i].path, imageRefs[j].path, refs[i].size) == 0) { found = true; break; }
                }
                reusable = found;
            }
            if (reusable) { return; }
            imageRefs = refs;
            imageCount = count;
            tableRead = false;
            memset(imageAddresses, 0, sizeof(imageAddresses));
        }
    };

    struct MachMetadata;

    struct Input : ImageDirectory
    {
        Reader          reader;
        UInt32          reads{0}, bytes{0}, candidates{0};
        bool            failed{false};
        void*           readerContext{nullptr};
        ContextReader   contextReader{nullptr};
        UInt8*          scanBuffer{nullptr};
        bool            readError{false};
        ImageDirectory* prefetch{nullptr};
        MachMetadata*   metadata{nullptr};
        static constexpr UInt32 ScanSize = 4096;

        Input(Reader readFn, Range bounds) : ImageDirectory{bounds}, reader{readFn} {}

        template<size_t Count>
        void prefetchDirectory(ImageDirectory& next, const ImageReference (&refs)[Count])
        {
            static_assert(Count > 0 && Count <= 16);
            next = {};
            next.cache = cache;
            next.imageRefs = refs;
            next.imageCount = Count;
            prefetch = &next;
        }

        template<size_t Count>
        void prefetchImages(Input& next, const ImageReference (&refs)[Count])
        {
            next               = {reader, cache};
            next.readerContext = readerContext;
            next.contextReader = contextReader;
            next.scanBuffer    = scanBuffer;
            if (tableRead) {
                static_cast<ImageDirectory&>(next) = *this;
                next.selectImages(cache.address, refs, Count);
                if (next.tableRead) { return; }
            }
            prefetchDirectory(next, refs);
        }

        bool read(UInt64 address, void* value, UInt32 size)
        {
            if (failed || !cache.contains(address, size) || reads >= 32768 || size > 32 * 1024 * 1024 - bytes) {
                failed = true;
                return false;
            }
            ++reads;
            bytes += size;
            if ((contextReader ? contextReader(readerContext, address, value, size) : reader(address, value, size)) != 0) {
                readError = true;
                failed = true;
                return false;
            }
            return true;
        }
    };

    inline UInt32 word(const UInt8* value)
    {
        UInt32 result;
        memcpy(&result, value, sizeof(result));
        return result;
    }

    inline UInt64 wide(const UInt8* value)
    {
        UInt64 result;
        memcpy(&result, value, sizeof(result));
        return result;
    }

    inline bool relativeTarget(UInt64 address, UInt32 offset, const UInt8* bytes, UInt64& target)
    {
        if (bytes == nullptr || address >= UserLimit - 4 || offset >= UserLimit - address - 4) { return false; }
        int displacement;
        memcpy(&displacement, bytes + offset, sizeof(displacement));
        const auto next = address + offset + 4;
        if (displacement < 0) {
            const auto magnitude = static_cast<UInt64>(-static_cast<long long>(displacement));
            if (next < magnitude) { return false; }
            target = next - magnitude;
        }
        else {
            if (next >= UserLimit || static_cast<UInt64>(displacement) >= UserLimit - next) { return false; }
            target = next + static_cast<UInt64>(displacement);
        }
        return true;
    }

    inline bool setRelative(UInt8* bytes, UInt32 offset, UInt64 address, UInt64 target)
    {
        if (bytes == nullptr || address >= UserLimit - 4 || offset >= UserLimit - address - 4) { return false; }
        const auto next = address + offset + 4;
        if (next >= UserLimit || target >= UserLimit) { return false; }
        const auto magnitude = target >= next ? target - next : next - target;
        if (magnitude > (target >= next ? 0x7FFFFFFFULL : 0x80000000ULL)) { return false; }
        const auto signedValue =
            target >= next ? static_cast<long long>(magnitude) : -static_cast<long long>(magnitude);
        const auto value = static_cast<int>(signedValue);
        memcpy(bytes + offset, &value, sizeof(value));
        return true;
    }

    struct Image
    {
        UInt64 address{0};
        Range  text;
        Range  constants[8]{};
        UInt32 constantCount{0};
        Range  segments[16]{};
        UInt32 segmentCount{0};
        bool   contains(UInt64 value, UInt32 size) const
        {
            for (UInt32 i = 0; i < segmentCount; ++i) {
                if (segments[i].contains(value, size)) { return true; }
            }
            return false;
        }
        bool constant(UInt64 value) const
        {
            for (UInt32 i = 0; i < constantCount; ++i) {
                if (constants[i].contains(value, 4)) { return true; }
            }
            return false;
        }
    };

    // One image within one resolution. A hit re-reads the exact header and all load commands
    // in one copy. Directory, VM mapping, function bodies and relative targets keep their own checks.
    struct MachMetadata
    {
        static constexpr UInt32 Capacity = Input::ScanSize + 1024;
        const ImageReference    target;
        UInt8                 (&scratch)[Capacity];
        UInt8                   bytes[Capacity];
        Image                   parsed;
        UInt64                  base{0}, slide{0}, cacheSize{0};
        UInt32                  length{0};

        MachMetadata(ImageReference targetPath, UInt8 (&buffer)[Capacity]) : target(targetPath), scratch(buffer) {}

        static bool tryRead(Input& input, UInt64 address, UInt8* out, UInt32 length)
        {
            // A whole-image read may cover padding which the normal parser does not require.
            // Failure leaves the ordinary parser's read/error budget intact.
            const auto reads = input.reads, transferred = input.bytes;
            const auto failed = input.failed, readError = input.readError;
            if (input.read(address, out, length)) { return true; }
            input.reads = reads;
            input.bytes = transferred;
            input.failed = failed;
            input.readError = readError;
            return false;
        }

        bool matches(Input& input, UInt64 address, UInt64 currentSlide) const
        {
            return length && parsed.address == address && base == input.cache.address && cacheSize == input.cache.size
                   && slide == currentSlide && tryRead(input, address, scratch, length)
                   && memcmp(scratch, bytes, length) == 0;
        }
    };

    // Indice della image table già visto per un path in una cache identica (base, dimensione, UUID, tabella).
    // È solo un suggerimento: chi lo usa rilegge la voce e il path dalla memoria del processo corrente, quindi
    // un indice errato produce al massimo una scansione completa. Seqlock senza attese: i lettori che trovano
    // una scrittura in corso considerano il memo vuoto, gli scrittori concorrenti rinunciano a pubblicare.
    struct DirectoryMemo
    {
        static constexpr UInt32 KeyCount = 4, ItemCount = 48;

        struct Key
        {
            UInt64 base, size, uuidLow, uuidHigh;
            UInt32 imagesOffset, imageCount;
        };

        struct Item
        {
            UInt64 pathHash;
            UInt32 pathSize, index;
        };

        struct Slot
        {
            Key    key;
            UInt32 valid, count;
            Item   items[ItemCount];
        };

        UInt32 sequence{0}, writer{0}, nextSlot{0};
        Slot   slots[KeyCount]{};

        static UInt64 hash(const char* path, UInt32 size)
        {
            UInt64 value = 0xCBF29CE484222325ULL;
            for (UInt32 i = 0; i < size; ++i) {
                value ^= static_cast<UInt8>(path[i]);
                value *= 0x100000001B3ULL;
            }
            return value;
        }

        static UInt64 load(const UInt64& value) { return __atomic_load_n(&value, __ATOMIC_RELAXED); }
        static UInt32 load(const UInt32& value) { return __atomic_load_n(&value, __ATOMIC_RELAXED); }
        static void   store(UInt64& value, UInt64 next) { __atomic_store_n(&value, next, __ATOMIC_RELAXED); }
        static void   store(UInt32& value, UInt32 next) { __atomic_store_n(&value, next, __ATOMIC_RELAXED); }

        static bool sameKey(const Key& stored, const Key& key)
        {
            return load(stored.base) == key.base && load(stored.size) == key.size
                   && load(stored.uuidLow) == key.uuidLow && load(stored.uuidHigh) == key.uuidHigh
                   && load(stored.imagesOffset) == key.imagesOffset && load(stored.imageCount) == key.imageCount;
        }

        // Riempie indices[i] per ogni path richiesto; false se manca anche un solo path o se c'è una scrittura.
        bool lookup(const Key& key, const UInt64* hashes, const UInt32* sizes, UInt32 count, UInt32* indices) const
        {
            const auto before = __atomic_load_n(&sequence, __ATOMIC_ACQUIRE);
            if (before & 1) { return false; }
            bool found = false;
            for (UInt32 s = 0; s < KeyCount && !found; ++s) {
                const auto& slot = slots[s];
                if (!load(slot.valid) || !sameKey(slot.key, key)) { continue; }
                const auto stored = load(slot.count);
                found             = stored <= ItemCount;
                for (UInt32 r = 0; found && r < count; ++r) {
                    bool hit = false;
                    for (UInt32 i = 0; i < stored; ++i) {
                        if (load(slot.items[i].pathHash) == hashes[r] && load(slot.items[i].pathSize) == sizes[r]) {
                            indices[r] = load(slot.items[i].index);
                            hit        = true;
                            break;
                        }
                    }
                    found = hit;
                }
            }
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            return found && __atomic_load_n(&sequence, __ATOMIC_RELAXED) == before;
        }

        void publish(const Key& key, const UInt64* hashes, const UInt32* sizes, const UInt32* indices, UInt32 count)
        {
            if (count == 0 || __atomic_exchange_n(&writer, 1U, __ATOMIC_ACQUIRE) != 0) { return; }
            const auto start = __atomic_load_n(&sequence, __ATOMIC_RELAXED);
            __atomic_store_n(&sequence, start + 1, __ATOMIC_RELAXED);
            __atomic_thread_fence(__ATOMIC_RELEASE);
            UInt32 target = KeyCount;
            for (UInt32 s = 0; s < KeyCount; ++s) {
                if (load(slots[s].valid) && sameKey(slots[s].key, key)) {
                    target = s;
                    break;
                }
            }
            if (target == KeyCount) {
                target    = nextSlot % KeyCount;
                nextSlot  = (target + 1) % KeyCount;
                auto& fresh = slots[target];
                store(fresh.valid, 0U);
                store(fresh.count, 0U);
                store(fresh.key.base, key.base);
                store(fresh.key.size, key.size);
                store(fresh.key.uuidLow, key.uuidLow);
                store(fresh.key.uuidHigh, key.uuidHigh);
                store(fresh.key.imagesOffset, key.imagesOffset);
                store(fresh.key.imageCount, key.imageCount);
                store(fresh.valid, 1U);
            }
            auto& slot = slots[target];
            for (UInt32 r = 0; r < count; ++r) {
                const auto stored = load(slot.count);
                UInt32     item   = stored;
                for (UInt32 i = 0; i < stored; ++i) {
                    if (load(slot.items[i].pathHash) == hashes[r] && load(slot.items[i].pathSize) == sizes[r]) {
                        item = i;
                        break;
                    }
                }
                if (item == ItemCount) { break; }
                store(slot.items[item].pathHash, hashes[r]);
                store(slot.items[item].pathSize, sizes[r]);
                store(slot.items[item].index, indices[r]);
                if (item == stored) { store(slot.count, stored + 1); }
            }
            __atomic_store_n(&sequence, start + 2, __ATOMIC_RELEASE);
            __atomic_store_n(&writer, 0U, __ATOMIC_RELEASE);
        }
    };

    inline DirectoryMemo& directoryMemo()
    {
        static DirectoryMemo value{};
        return value;
    }

    __attribute__((noinline))
    inline bool imageForCache(Input& input, UInt64 base, Image& image, const char* pathName, UInt32 pathSize)
    {
        UInt8 header[456];
        if (!pathName || pathSize == 0 || pathSize > 256 || !input.reader || base >= UserLimit - sizeof(header)
            || (base & 4095) != 0)
        {
            return false;
        }
        if (input.reader(base, header, sizeof(header)) != 0) {
            input.readError = true;
            return false;
        }
        if (memcmp(header, "dyld_v1 x86_64h", 16) != 0) { return false; }
        // Darwin 25 的现代 image table；所有元数据都必须落在主缓存的首个只读映射内。
        const auto mappingOffset = word(header + 16), mappingCount = word(header + 20);
        const auto unslid = wide(header + 224), size = wide(header + 232), maxSlide = wide(header + 240);
        if (mappingOffset < sizeof(header) || mappingOffset > 65536 || mappingCount == 0 || mappingCount > 64
            || unslid == 0 || unslid > base || base - unslid > maxSlide || size == 0 || size > 0x1000000000ULL
            || size > UserLimit - base)
        {
            return false;
        }
        if (input.cache.address != base || input.cache.size != size) { input.tableRead = false; }
        input.cache = {base, size};
        UInt8 mapping[32];
        if (!input.read(base + mappingOffset, mapping, sizeof(mapping)) || wide(mapping) != unslid
            || wide(mapping + 16) != 0 || (word(mapping + 28) & 1) == 0)
        {
            return false;
        }
        const auto metadataSize = wide(mapping + 8);
        if (metadataSize == 0 || metadataSize > size) { return false; }
        const Range metadata{base, metadataSize < 16 * 1024 * 1024 ? metadataSize : 16 * 1024 * 1024};
        const auto  imagesOffset = word(header + 448), imageCount = word(header + 452);
        if (imageCount == 0 || imageCount > 8192 || imagesOffset < sizeof(header)
            || !metadata.contains(base + imagesOffset, static_cast<UInt64>(imageCount) * 32))
        {
            return false;
        }
        const auto slide = base - unslid;
        UInt64     imageAddress{0};
        UInt32     pathReadSize = pathSize;
        UInt32     requestedSlot = input.imageCount;
        if (input.imageCount > 16 || (input.imageCount && !input.imageRefs)) { return false; }
        for (UInt32 p = 0; p < input.imageCount; ++p) {
            if (!input.imageRefs[p].path || input.imageRefs[p].size > 256 || input.imageRefs[p].size == 0) {
                return false;
            }
            if (pathReadSize < input.imageRefs[p].size) { pathReadSize = input.imageRefs[p].size; }
            if (input.imageRefs[p].size == pathSize && memcmp(input.imageRefs[p].path, pathName, pathSize) == 0) {
                requestedSlot = p;
            }
        }
        // A completed directory only covers its selected paths. Start retries from an empty index.
        if (requestedSlot == input.imageCount) { input.tableRead = false; }
        if (!input.tableRead) { memset(input.imageAddresses, 0, sizeof(input.imageAddresses)); }
        UInt8 entries[512];
        Range pathWindow;
        auto* next = input.tableRead ? nullptr : input.prefetch;
        input.prefetch = nullptr;
        for (UInt32 i = 0; next && i < next->imageCount; ++i) {
            const auto& ref = next->imageRefs[i];
            if (!ref.path || ref.size == 0 || ref.size > pathReadSize) { next = nullptr; }
        }
        // Path cercati da questa scansione: selezione corrente, path richiesto se fuori selezione, prefetch.
        constexpr UInt32 MaxWanted = 33;
        const char*      wantedPaths[MaxWanted];
        UInt32           wantedSizes[MaxWanted], wantedIndices[MaxWanted];
        UInt64           wantedHashes[MaxWanted];
        UInt32           wantedCount = 0;
        bool             memoUsable  = !input.tableRead && !input.failed;
        const auto       want        = [&](const char* path, UInt32 pathLength)
        {
            for (UInt32 w = 0; w < wantedCount; ++w) {
                if (wantedSizes[w] == pathLength && memcmp(wantedPaths[w], path, pathLength) == 0) { return; }
            }
            if (wantedCount == MaxWanted) {
                memoUsable = false;
                return;
            }
            wantedPaths[wantedCount]    = path;
            wantedSizes[wantedCount]    = pathLength;
            wantedIndices[wantedCount]  = imageCount;
            wantedHashes[wantedCount++] = DirectoryMemo::hash(path, pathLength);
        };
        for (UInt32 p = 0; memoUsable && p < input.imageCount; ++p) { want(input.imageRefs[p].path, input.imageRefs[p].size); }
        if (memoUsable && requestedSlot == input.imageCount) { want(pathName, pathSize); }
        for (UInt32 p = 0; memoUsable && next && p < next->imageCount; ++p) {
            want(next->imageRefs[p].path, next->imageRefs[p].size);
        }
        bool               memoHit = false;
        DirectoryMemo::Key memoKey{base, size, wide(header + 88), wide(header + 96), imagesOffset, imageCount};
        if (memoUsable && wantedCount != 0
            && directoryMemo().lookup(memoKey, wantedHashes, wantedSizes, wantedCount, wantedIndices))
        {
            // Ogni voce si riverifica nella memoria del processo: indirizzo, path esatto e limiti come nella scansione.
            const auto savedNext = next;
            bool       verified  = true;
            for (UInt32 w = 0; verified && w < wantedCount; ++w) {
                const auto index = wantedIndices[w];
                // entries è libero fino alla scansione: voce nei primi 32 byte, path (≤ 256) da 64.
                auto*      path  = reinterpret_cast<char*>(entries + 64);
                verified = index < imageCount
                           && input.read(base + imagesOffset + static_cast<UInt64>(index) * 32, entries, 32);
                if (!verified) { break; }
                const auto pathOffset = word(entries + 24);
                const auto address    = wide(entries);
                verified = metadata.contains(base + pathOffset, wantedSizes[w])
                           && input.read(base + pathOffset, path, wantedSizes[w])
                           && memcmp(path, wantedPaths[w], wantedSizes[w]) == 0 && address >= unslid
                           && address - unslid < size;
                if (!verified) { break; }
                for (UInt32 p = 0; p < input.imageCount; ++p) {
                    const auto& ref = input.imageRefs[p];
                    if (ref.size == wantedSizes[w] && memcmp(ref.path, path, ref.size) == 0) {
                        input.imageAddresses[p] = address + slide;
                    }
                }
                for (UInt32 p = 0; next && p < next->imageCount; ++p) {
                    const auto& ref = next->imageRefs[p];
                    if (ref.size == wantedSizes[w] && memcmp(ref.path, path, ref.size) == 0) {
                        next->imageAddresses[p] = address + slide;
                    }
                }
                if (requestedSlot == input.imageCount && pathSize == wantedSizes[w]
                    && memcmp(path, pathName, pathSize) == 0)
                {
                    imageAddress = address + slide;
                }
            }
            if (verified) { memoHit = true; }
            else {
                // Il suggerimento non regge: ripartire da zero con la scansione completa e un budget non esaurito.
                if (input.failed) { return false; }
                memset(input.imageAddresses, 0, sizeof(input.imageAddresses));
                if (savedNext) { memset(savedNext->imageAddresses, 0, sizeof(savedNext->imageAddresses)); }
                imageAddress = 0;
                for (UInt32 w = 0; w < wantedCount; ++w) { wantedIndices[w] = imageCount; }
            }
        }
        for (UInt32 i = 0; !memoHit && !input.tableRead && i < imageCount;) {
            const auto count = imageCount - i < 16 ? imageCount - i : 16;
            if (!input.read(base + imagesOffset + static_cast<UInt64>(i) * 32, entries, count * 32)) { return false; }
            for (UInt32 j = 0; j < count; ++j) {
                const auto* entry      = entries + j * 32;
                const auto  pathOffset = word(entry + 24);
                if (!metadata.contains(base + pathOffset, pathReadSize)) { return false; }
                char        localPath[256];
                const char* path = localPath;
                if (input.scanBuffer) {
                    // 路径密集存放于只读元数据区；复用事务缓冲，避免每个目录项单独 copyin。
                    const auto address = base + pathOffset;
                    if (!pathWindow.contains(address, pathReadSize)) {
                        const auto remaining = metadata.size - pathOffset;
                        const auto length    = remaining < Input::ScanSize ? UInt32(remaining) : Input::ScanSize;
                        if (!input.read(address, input.scanBuffer, length)) { return false; }
                        pathWindow = {address, length};
                    }
                    path = reinterpret_cast<const char*>(input.scanBuffer + (address - pathWindow.address));
                }
                else if (!input.read(base + pathOffset, localPath, pathReadSize)) {
                    return false;
                }
                const auto address = wide(entry);
                for (UInt32 w = 0; memoUsable && w < wantedCount; ++w) {
                    if (memcmp(path, wantedPaths[w], wantedSizes[w]) != 0) { continue; }
                    // Un path ripetuto non entra nel memo: la scansione completa resta l'unica a giudicarlo.
                    wantedIndices[w] = wantedIndices[w] == imageCount ? i + j : imageCount + 1;
                }
                if (!input.recordImage(path, address, unslid, size, slide)) { return false; }
                if (next && !next->recordImage(path, address, unslid, size, slide)) { next = nullptr; }
                if (requestedSlot != input.imageCount || memcmp(path, pathName, pathSize) != 0) { continue; }
                if (imageAddress != 0 || address < unslid || address - unslid >= size) { return false; }
                imageAddress = address + slide;
            }
            i += count;
        }
        if (!memoHit && memoUsable && !input.tableRead) {
            // Pubblica solo i path trovati da una scansione completa riuscita; gli assenti restano fuori dal memo.
            UInt32 found = 0;
            for (UInt32 w = 0; w < wantedCount; ++w) {
                if (wantedIndices[w] >= imageCount) { continue; }
                wantedHashes[found]  = wantedHashes[w];
                wantedSizes[found]   = wantedSizes[w];
                wantedIndices[found] = wantedIndices[w];
                ++found;
            }
            directoryMemo().publish(memoKey, wantedHashes, wantedSizes, wantedIndices, found);
        }
        if (next) {
            next->cache     = input.cache;
            next->tableRead = true;
            for (UInt32 i = 0; i < next->imageCount; ++i) {
                if (!next->imageAddresses[i]) { next->tableRead = false; break; }
            }
        }
        if (input.imageCount) {
            // A complete scan also proves missing images to the negative cache.
            input.tableRead = true;
            for (UInt32 p = 0; p < input.imageCount; ++p) {
                if (!input.imageAddresses[p]) { return false; }
            }
            if (requestedSlot != input.imageCount) { imageAddress = input.imageAddresses[requestedSlot]; }
        }
        if (imageAddress == 0) { return false; }
        auto* snapshot = input.metadata;
        if (snapshot && (snapshot->target.size != pathSize || memcmp(snapshot->target.path, pathName, pathSize) != 0)) {
            snapshot = nullptr;
        }
        if (snapshot) {
            if (snapshot->matches(input, imageAddress, slide)) {
                image = snapshot->parsed;
                return true;
            }
            snapshot->length = 0;
        }
        image.address = imageAddress;
        UInt8 mach[32];
        if (!input.read(imageAddress, mach, sizeof(mach)) || word(mach) != 0xFEEDFACF || word(mach + 4) != 0x01000007
            || (word(mach + 12) != 6 && word(mach + 12) != 8))
        {
            return false;
        }
        const auto commands = word(mach + 16), commandSize = word(mach + 20);
        if (commands == 0 || commands > 128 || commandSize > 65536
            || !input.cache.contains(imageAddress + 32, commandSize))
        {
            return false;
        }
        // Comandi di caricamento letti a finestre di ScanSize nel buffer di scansione (libero dopo la directory),
        // invece di una copyin per intestazione; senza buffer letture puntuali come prima. Stessi controlli di limiti.
        if (snapshot
            && (commandSize > MachMetadata::Capacity - sizeof(mach)
                || !MachMetadata::tryRead(input, imageAddress + sizeof(mach), snapshot->bytes + sizeof(mach),
                                          commandSize)))
        {
            snapshot = nullptr;
        }
        UInt32     windowStart = 0, windowLength = 0;
        const auto fetch       = [&](UInt32 offset, void* out, UInt32 length)
        {
            if (offset > commandSize || length > commandSize - offset) { return false; }
            if (snapshot) {
                memcpy(out, snapshot->bytes + sizeof(mach) + offset, length);
                return true;
            }
            if (!input.scanBuffer || length > Input::ScanSize) {
                return input.read(imageAddress + 32 + offset, out, length);
            }
            if (offset < windowStart || offset - windowStart > windowLength
                || length > windowLength - (offset - windowStart))
            {
                const auto remaining = commandSize - offset;
                windowLength         = remaining < Input::ScanSize ? remaining : Input::ScanSize;
                windowStart          = offset;
                if (!input.read(imageAddress + 32 + offset, input.scanBuffer, windowLength)) {
                    windowLength = 0;
                    return false;
                }

            }
            memcpy(out, input.scanBuffer + (offset - windowStart), length);
            return true;
        };
        UInt32 cursor{0};
        for (UInt32 i = 0; i < commands; ++i) {
            UInt8 command[72];
            if (cursor > commandSize || commandSize - cursor < 8 || !fetch(cursor, command, 8)) { return false; }
            const auto kind = word(command), length = word(command + 4);
            if (length < 8 || (length & 7) != 0 || length > commandSize - cursor) { return false; }
            if (kind == 0x19) {
                if (length < sizeof(command) || !fetch(cursor, command, sizeof(command))) {
                    return false;
                }
                const auto sections = word(command + 64);
                if (sections > 64 || length != 72 + sections * 80) { return false; }
                const auto segmentStart = wide(command + 24), segmentSize = wide(command + 32);
                if (segmentStart < unslid || segmentStart - unslid >= size
                    || segmentSize > size - (segmentStart - unslid))
                {
                    return false;
                }
                const Range segment{segmentStart + slide, segmentSize};
                if (image.segmentCount == 16) { return false; }
                image.segments[image.segmentCount++] = segment;
                // The directory pass is over. Reuse its stack buffer for consecutive section headers.
                constexpr UInt32 SectionSize = 80, SectionsPerBatch = sizeof(entries) / SectionSize;
                for (UInt32 j = 0; j < sections; ++j) {
                    const auto slot = j % SectionsPerBatch;
                    if (slot == 0) {
                        const auto count = sections - j < SectionsPerBatch ? sections - j : SectionsPerBatch;
                        if (!fetch(cursor + 72 + j * SectionSize, entries, count * SectionSize)) { return false; }
                    }
                    const auto* section = entries + slot * SectionSize;
                    const auto address = wide(section + 32), sectionSize = wide(section + 40);
                    if (address < unslid || address - unslid >= size || !segment.contains(address + slide, sectionSize))
                    {
                        return false;
                    }
                    if (memcmp(section, "__text\0", 7) == 0 && (word(command + 60) & 5) == 5) {
                        if (image.text.size != 0 || sectionSize == 0 || sectionSize > 64 * 1024 * 1024) {
                            return false;
                        }
                        image.text = {address + slide, sectionSize};
                    }
                    if (memcmp(section, "__const\0", 8) == 0 && (word(command + 60) & 1) != 0) {
                        if (image.constantCount == 8) { return false; }
                        image.constants[image.constantCount++] = {address + slide, sectionSize};
                    }
                }
            }
            cursor += length;
        }
        if (cursor != commandSize || image.text.size == 0) { return false; }
        if (snapshot) {
            memcpy(snapshot->bytes, mach, sizeof(mach));
            snapshot->parsed = image;
            snapshot->base = base;
            snapshot->slide = slide;
            snapshot->cacheSize = size;
            snapshot->length = sizeof(mach) + commandSize;
        }
        return true;
    }

}    // namespace UserSharedCache
