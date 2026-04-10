#pragma once

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>
#include<atomic>

#include "common/util/hash_util.h"

namespace bustub {

template <typename KeyType>
class CountMinSketch {
 public:
  explicit CountMinSketch(uint32_t width, uint32_t depth):width_(width),depth_(depth){
    if (width == 0 || depth == 0) throw std::invalid_argument("长宽要大于0");
    hash_functions_.reserve(depth_);
    for(uint32_t i=0;i<depth_;i++) hash_functions_.emplace_back(HashFunction(i));//用行数当种子 
    table=std::vector<std::vector<std::atomic<uint32_t>>>(depth_);
    for(uint32_t i=0;i<depth_;i++) table[i]=std::vector<std::atomic<uint32_t>>(width_);
  }

  CountMinSketch() = delete;                                            // 禁用默认构造函数
  CountMinSketch(const CountMinSketch &) = delete;                      // 禁用拷贝构造函数
  auto operator=(const CountMinSketch &) -> CountMinSketch & = delete;  // 禁用拷贝赋值

  CountMinSketch(CountMinSketch &&other) noexcept:width_(other.width_),depth_(other.depth_)
  ,hash_functions_(std::move(other.hash_functions_)),table(std::move(other.table)) 
  {
    other.width_=0;//将被移动的对象参数重置，防止它在析构时出现问题                           
    other.depth_=0;
  }// 移动构造函数
  auto operator=(CountMinSketch &&other) noexcept -> CountMinSketch &  // 移动赋值运算符
  {
    //防止自赋值
    if(this!=&other)
    {
      width_=other.width_;
      depth_=other.depth_;
      hash_functions_=std::move(other.hash_functions_);
      table=std::move(other.table);

      other.width_=0;//重制other
      other.depth_=0;
    }
    return *this;
  }

  void Insert(const KeyType &item)//统计插入
  {
    for(uint32_t i=0;i<depth_;i++)
    {
      size_t col =hash_functions_[i](item);
      table[i][col].fetch_add(1,std::memory_order_relaxed);
    }
  }

  auto Count(const KeyType &item) const -> uint32_t//查询找最小值
  {
     uint32_t min=UINT32_MAX;
     for(uint32_t i=0;i<depth_;i++)
     {
      size_t col=hash_functions_[i](item);
      uint32_t current_val =table[i][col].load(std::memory_order_relaxed);
      if(current_val<min) min=current_val;
     }
     return min;
  }

  void Clear()//清空
  {
     for(uint32_t i=0;i<depth_;i++)
     {
      for(uint32_t j=0;j<width_;j++)
      {
        table[i][j].store(0,std::memory_order_relaxed);
      }
     }
  }

  void Merge(const CountMinSketch<KeyType> &other)//把分块统计结果合并
  {
    if(width_!=other.width_||depth_!=other.depth_)
    {
      throw std::invalid_argument("尺寸不一致无法合并");
    }
    for(uint32_t i=0;i<depth_;i++)
    {
      for(uint32_t j=0;j<width_;j++)
      {
        uint32_t other_val=other.table[i][j].load(std::memory_order_relaxed);
        table[i][j].fetch_add(other_val,std::memory_order_relaxed);
      }
    }
  }

  //找前k个值
  auto TopK(uint16_t k, const std::vector<KeyType> &candidates) -> std::vector<std::pair<KeyType, uint32_t>>
  {
    std::vector<std::pair<KeyType,uint32_t>> list;
    list.reserve(candidates.size());

    for(const auto &item:candidates)
    {
      uint32_t estimate=Count(item);
      list.emplace_back(item,estimate);
    }

    std::sort(list.begin(),list.end(),[](const auto &a,const auto &b){return a.second>b.second;});

    uint16_t topk=std::min(k,static_cast<uint16_t>(list.size()));
    return std::vector<std::pair<KeyType,uint32_t>>(list.begin(),list.begin()+topk);
  }

 private:
  uint32_t width_;//列数，一个哈希函数的桶数
  uint32_t depth_;//行数，一行一个哈希函数

  std::vector<std::function<size_t(const KeyType &)>> hash_functions_;//哈希函数

  constexpr static size_t SEED_BASE = 15445;

  inline auto HashFunction(size_t seed) -> std::function<size_t(const KeyType &)> //哈希函数生成器
  {    
    uint32_t cur_width=width_;                                                                           
    return [seed, cur_width](const KeyType &item) -> size_t //返回一个lambda函数
    {
      auto h1 = std::hash<KeyType>{}(item);
      auto h2 = bustub::HashUtil::CombineHashes(seed, SEED_BASE);
      return bustub::HashUtil::CombineHashes(h1, h2) % cur_width;
    };
  }
  std::vector<std::vector<std::atomic<uint32_t>>> table;
};

}