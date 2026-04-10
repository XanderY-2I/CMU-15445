//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// hash_util.h
//
// Identification: src/include/common/util/hash_util.h
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#pragma once

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>

#include "common/macros.h"
#include "type/value.h"

namespace bustub {

using hash_t = std::size_t;  // 哈希值类型，通常为 size_t

class HashUtil {
 private:
  static const hash_t PRIME_FACTOR = 10000019;  // 一个大质数，用于哈希求和时取模

 public:
  // 对一段字节数组计算哈希值
  static inline auto HashBytes(const char *bytes, size_t length) -> hash_t {
    // 参考实现：https://github.com/greenplum-db/gpos/...
    hash_t hash = length;  // 初始化为长度
    for (size_t i = 0; i < length; ++i) {
      // 左移 + 右移混合，再与当前字节做异或
      hash = ((hash << 5) ^ (hash >> 27)) ^ static_cast<int8_t>(bytes[i]);
    }
    return hash;
  }

  // 将两个哈希值组合成一个新的哈希值（用于复合键）
  static inline auto CombineHashes(hash_t l, hash_t r) -> hash_t {
    hash_t both[2] = {};
    both[0] = l;
    both[1] = r;
    // 将两个 hash 拼成字节数组再统一哈希
    return HashBytes(reinterpret_cast<char *>(both), sizeof(hash_t) * 2);
  }

  // 将两个哈希值相加（带模），用于简单组合
  static inline auto SumHashes(hash_t l, hash_t r) -> hash_t {
    return (l % PRIME_FACTOR + r % PRIME_FACTOR) % PRIME_FACTOR;
  }

  // 对任意类型 T 的对象内容进行哈希（按字节）
  template <typename T>
  static inline auto Hash(const T *ptr) -> hash_t {
    return HashBytes(reinterpret_cast<const char *>(ptr), sizeof(T));
  }

  // 对指针本身的地址进行哈希（不是指针指向的内容）
  template <typename T>
  static inline auto HashPtr(const T *ptr) -> hash_t {
    return HashBytes(reinterpret_cast<const char *>(&ptr), sizeof(void *));
  }

  /** @return 返回 Value 对象的哈希值 */
  static inline auto HashValue(const Value *val) -> hash_t {
    switch (val->GetTypeId()) {
      case TypeId::TINYINT: {
        // 统一转换为 int64 再哈希，避免不同整数类型哈希不一致
        auto raw = static_cast<int64_t>(val->GetAs<int8_t>());
        return Hash<int64_t>(&raw);
      }
      case TypeId::SMALLINT: {
        auto raw = static_cast<int64_t>(val->GetAs<int16_t>());
        return Hash<int64_t>(&raw);
      }
      case TypeId::INTEGER: {
        auto raw = static_cast<int64_t>(val->GetAs<int32_t>());
        return Hash<int64_t>(&raw);
      }
      case TypeId::BIGINT: {
        auto raw = static_cast<int64_t>(val->GetAs<int64_t>());
        return Hash<int64_t>(&raw);
      }
      case TypeId::BOOLEAN: {
        auto raw = val->GetAs<bool>();
        return Hash<bool>(&raw);
      }
      case TypeId::DECIMAL: {
        auto raw = val->GetAs<double>();
        return Hash<double>(&raw);
      }
      case TypeId::VARCHAR: {
        // 字符串直接按字节数组哈希
        auto raw = val->GetData();
        auto len = val->GetStorageSize();
        return HashBytes(raw, len);
      }
      case TypeId::TIMESTAMP: {
        auto raw = val->GetAs<uint64_t>();
        return Hash<uint64_t>(&raw);
      }
      default: {
        // 未实现类型直接报错
        UNIMPLEMENTED("Unsupported type.");
      }
    }
  }
};

}  // namespace bustub