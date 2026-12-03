"""验证启动解析的映像路径缓冲、完整目录检查和读取失败拒绝，不访问 GPU。"""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/cache-metadata-regression'


def main():
    stub = WORK / 'stubs/IOKit'
    stub.mkdir(parents=True, exist_ok=True)
    (stub / 'IOTypes.h').write_text('#pragma once\n#include <cstdint>\nusing UInt8=uint8_t;using UInt32=uint32_t;using UInt64=uint64_t;\n')
    source = r'''
#include <cassert>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <UserVideoDecodeResolver.hpp>
static std::map<std::string,unsigned> properties;
#include "user-cache-dynamic.hpp"
static unsigned calls;
static uint64_t unreadable;
static int counted(uint64_t address,void* data,size_t size){
 calls++;
 if(unreadable>=address&&unreadable-address<size)return 1;
 return reader(address,data,size);
}
static void setup(){
 using namespace UserVideoDecodeData;
 cache(ResolverImages,ResolverFunctions,true);
 blocks[base].resize(0x100000);
 word64(base+0x308,0x100000);word32(base+452,2048);
 for(unsigned i=0;i<2048;i++){
  auto path=base+0x20000+i*256;
  char name[256]{};snprintf(name,sizeof(name),"/unused/image/%u",i);
  if(i<imagePaths.size())snprintf(name,sizeof(name),"%s",imagePaths[i].c_str());
  put(path,name,sizeof(name));
  word64(base+0x1000+i*32,i<imageAddresses.size()?imageAddresses[i]-0x200000:unslid+0x9000000+i*4096);
  word32(base+0x1018+i*32,path-base);
 }
 calls=0;unreadable=0;
 // 每个用例都改写同一 UUID 的目录内容；真实缓存不可变，因此在此清空跨进程索引备忘。
 UserSharedCache::directoryMemo()={};
}
static bool inspect(bool buffered,unsigned index=0){
 using namespace UserSharedCache;
 Input input{counted,{}};UInt8 scan[Input::ScanSize];if(buffered)input.scanBuffer=scan;
 input.selectImages(base,UserVideoDecodeData::ResolverImages,UserVideoDecodeResolver::ImageCount);
 Image image;
 auto& ref=UserVideoDecodeData::ResolverImages[index];
 bool ok=imageForCache(input,base,image,ref.path,ref.size);
 if(ok){assert(image.address==imageAddresses[index]);assert(input.tableRead);}
 return ok;
}
static void testPrefetch(bool buffered) {
 using namespace UserSharedCache;
 const auto& names = UserVideoDecodeData::ResolverImages;
 const ImageReference required[] = {names[0], names[2]};
 const ImageReference optional[] = {names[1]};
 for (unsigned variant = 0; variant < 4; ++variant) {
  setup();
  if (variant == 1) { char missing = '!'; put(base+0x20100, &missing, 1); }
  if (variant == 2) { word32(base+0x1018+2047*32, 0x20100); }
  if (variant == 3) { word64(base+0x1000+32, unslid-1); }
  Input primary{counted,{}}, next{nullptr,{}};
  UInt8 scan[Input::ScanSize];
  if (buffered) primary.scanBuffer = scan;
  primary.selectImages(base, required, 2);
  primary.prefetchImages(next, optional);
  Image first;
  assert(imageForCache(primary, base, first, required[0].path, required[0].size));
  assert(first.address == imageAddresses[0] && next.reads == 0 && !next.failed);
  assert(next.tableRead == (variant == 0));
  next.selectImages(base, optional, 1);
  Image second;
  assert(imageForCache(next, base, second, optional[0].path, optional[0].size) == (variant == 0));
  if (variant == 0) { assert(second.address == imageAddresses[1] && next.reads < primary.reads); }
 }
}
static void testDirectoryRetry(bool buffered) {
 using namespace UserSharedCache;
 setup();
 const auto& names = UserVideoDecodeData::ResolverImages;
 const ImageReference required[] = {names[0], names[1]};
 Input input{counted,{}};
 UInt8 scan[Input::ScanSize];
 if (buffered) input.scanBuffer = scan;
 auto lookup = [&](const ImageReference& path, unsigned index) {
  Image image;
  return imageForCache(input, base, image, path.path, path.size) && image.address == imageAddresses[index];
 };
 input.selectImages(base, required, 2);
 const char missing = '!';
 put(base+0x20100, &missing, 1);
 assert(!lookup(required[0], 0));
 assert(input.tableRead && input.imageAddresses[1] == 0);
 input.selectImages(base, required, 1);
 assert(lookup(required[0], 0) && input.tableRead);
 // A later, unindexed name still needs a complete scan, including duplicate checks.
 assert(lookup(names[2], 2));
 word32(base+0x1018+2047*32, 0x20200);
 UserSharedCache::directoryMemo() = {};
 assert(!lookup(names[2], 2));
}
// 跨进程索引备忘：同一缓存的第二个进程只核验所需目录项；索引失效或重复路径都回到完整扫描。
static void testDirectoryMemo(bool buffered){
 setup();
 assert(inspect(buffered));const auto full=calls;
 calls=0;assert(inspect(buffered));const auto memo=calls;
 printf("memo reads %u -> %u\n",full,memo);fflush(stdout);
 assert(memo*8<full);
 // 备忘指向的目录项路径被改写：核验失败后完整扫描给出与无备忘时相同的结论。
 char wrong='!';put(base+0x20000,&wrong,1);calls=0;assert(!inspect(buffered));assert(calls>memo);
 // 目录项交换位置：旧索引失效，完整扫描找到新位置并更新备忘。
 setup();assert(inspect(buffered));
 const auto& names=UserVideoDecodeData::ResolverImages;
 put(base+0x20000+2000*256,names[0].path,names[0].size);word64(base+0x1000+2000*32,imageAddresses[0]-0x200000);
 word32(base+0x1018+2000*32,0x20000+2000*256);
 char other[256]{};snprintf(other,sizeof(other),"/moved/image");put(base+0x20000,other,sizeof(other));
 calls=0;assert(inspect(buffered));assert(calls>memo);
 calls=0;assert(inspect(buffered));assert(calls==memo);
 // 重复路径不进入备忘：每次都由完整扫描拒绝。
 setup();word32(base+0x1018+2047*32,0x20000);
 assert(!inspect(buffered));calls=0;assert(!inspect(buffered));assert(calls>memo*8);
}
static void testMachMetadata(){
 using namespace UserSharedCache;
 setup();
 const auto& names=UserVideoDecodeData::ResolverImages;
 Input input{counted,{}};
 UInt8 scratch[MachMetadata::Capacity];
 MachMetadata memo{names[0],scratch};
 input.scanBuffer=scratch;
 input.selectImages(base,names,UserVideoDecodeResolver::ImageCount);
 auto parse=[&](unsigned index, Image& image){
  return imageForCache(input,base,image,names[index].path,names[index].size);
 };
 Image first;
 assert(parse(0,first));
 calls=0; Image original;
 assert(parse(0,original)); const auto baseline=calls;
 input.metadata=&memo;Image captured;assert(parse(0,captured)&&memo.length>32);
 calls=0;Image hit;assert(parse(0,hit));const auto warm=calls;
 assert(warm < baseline && hit.address == original.address && hit.text.address == original.text.address
        && hit.text.size == original.text.size && hit.segmentCount == original.segmentCount);
 printf("per-transaction Mach metadata reads %u -> %u\n",baseline,warm);
 // A different image leaves the snapshot alone. Changed commands must be parsed again.
 Image other;assert(parse(1,other)&&other.address!=captured.address);
 word32(imageAddresses[0]+32+4,0);
 Image changed;assert(!parse(0,changed));
 setup();input={counted,{}};input.scanBuffer=scratch;input.metadata=&memo;memo.length=0;
 uint32_t commands=0, size=0;
 assert(reader(imageAddresses[0]+16,&commands,4)==0 && reader(imageAddresses[0]+20,&size,4)==0);
 constexpr uint32_t extended=4104;
 assert(size+8<4096);
 word32(imageAddresses[0]+16,commands+1);word32(imageAddresses[0]+20,extended);
 word32(imageAddresses[0]+32+size,0x1b);word32(imageAddresses[0]+32+size+4,extended-size);
 Image padded;assert(parse(0,padded)&&memo.length==32+extended);
 unreadable=imageAddresses[0]+memo.length-1;
 Image fallback;assert(parse(0,fallback)&&!memo.length&&!input.failed&&!input.readError);
 assert(fallback.text.address==padded.text.address && fallback.segmentCount==padded.segmentCount);

 // A bulk read can overlap inaccessible data. The ordinary parser must still reject required bytes.
 setup();input={counted,{}};input.scanBuffer=scratch;input.metadata=&memo;memo.length=0;
 Image fresh;assert(parse(0,fresh));unreadable=imageAddresses[0]+32;
 Image failed;assert(!parse(0,failed));
}
int main(){
 testMachMetadata();
 unsigned reads[2]{};
 for(unsigned variant=0;variant<2;variant++){setup();assert(inspect(variant));reads[variant]=calls;}
 // 启动时完整检查 2048 项目录，底层读取应至少减少四倍。
 printf("metadata reads %u -> %u\n",reads[0],reads[1]);fflush(stdout);
 assert(reads[1]*4<reads[0]);
 for(bool buffered:{false,true}){
  testPrefetch(buffered);
  testDirectoryRetry(buffered);
  testDirectoryMemo(buffered);
  // 最后一项的重复目标也必须拒绝，不能在找到所需映像后提前结束。
  setup();word32(base+0x1018+2047*32,0x20000);assert(!inspect(buffered));
  setup();word32(base+0x1018+2047*32,0x100000-1);assert(!inspect(buffered));
  setup();unreadable=base+0x20000;assert(!inspect(buffered));
  setup();char wrong='!';put(base+0x20000,&wrong,1);assert(!inspect(buffered));
  setup();assert(inspect(buffered,1));
 }
 // 路径跨越已有窗口末尾时重新读取；乱序路径和元数据末尾也保持相同结果。
 setup();auto& ref=UserVideoDecodeData::ResolverImages[1];
 put(base+0x20ff8,ref.path,ref.size);word32(base+0x1018+32,0x20ff8);
 assert(inspect(true,1));
 for(bool buffered:{false,true}){
  setup();auto& last=UserVideoDecodeData::ResolverImages[0];
  unsigned maxPath=0;for(auto& image:UserVideoDecodeData::ResolverImages)maxPath=std::max(maxPath,image.size);
  put(base+0x100000-maxPath,last.path,last.size);
  word32(base+0x1018,0x100000-maxPath);assert(inspect(buffered));
 }
 // 新调用不能沿用旧路径内容。
 setup();assert(inspect(true));char changed='!';put(base+0x20000,&changed,1);assert(!inspect(true));
 puts("PASS metadata: read reduction, duplicate/missing/bounds/fault rejection, unaligned paths, cross-process directory memo");
}
'''
    path, executable = WORK / 'test.cpp', WORK / 'test'
    path.write_text(source)
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-O2', '-fsanitize=address,undefined',
                    '-fno-omit-frame-pointer', '-I' + str(WORK / 'stubs'),
                    '-I' + str(ROOT / 'NootedRed'), '-I' + str(ROOT / 'tools/fixtures'),
                    str(path), '-o', str(executable)], check=True, timeout=60)
    subprocess.run([str(executable)], check=True, timeout=60)


if __name__ == '__main__':
    main()
