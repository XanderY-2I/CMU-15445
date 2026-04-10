#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

#include "common/config.h"
#include "common/macros.h"
#include "storage/table/tuple.h"

namespace bustub {

/**
 * Page to hold the intermediate data for external merge sort and hash join.
 * Supports variable-length tuples.
 */
class IntermediateResultPage {
 public:
  void Init() {
    tuple_count_ = 0;
    free_space_pointer_ = BUSTUB_PAGE_SIZE;
  }

  auto GetTupleCount() const -> uint32_t { return tuple_count_; }

  auto InsertTuple(const Tuple &tuple) -> bool {
    const auto payload_size = static_cast<uint32_t>(sizeof(uint32_t) + tuple.GetLength());
    const auto slot_end = static_cast<uint32_t>(INTERMEDIATE_RESULT_PAGE_HEADER_SIZE + (tuple_count_ + 1) * sizeof(SlotInfo));
    if (free_space_pointer_ < slot_end + payload_size) {
      return false;
    }

    const auto tuple_offset = free_space_pointer_ - payload_size;
    tuple.SerializeTo(page_start_ + tuple_offset);
    slots_[tuple_count_] = SlotInfo{tuple_offset, payload_size};
    tuple_count_ += 1;
    free_space_pointer_ = tuple_offset;
    return true;
  }

  auto GetTuple(uint32_t tuple_idx) const -> Tuple {
    BUSTUB_ENSURE(tuple_idx < tuple_count_, "IntermediateResultPage tuple index out of range");
    Tuple tuple;
    tuple.DeserializeFrom(page_start_ + slots_[tuple_idx].offset_);
    return tuple;
  }

  auto GetRemainingSpace() const -> uint32_t {
    const auto used_for_header = static_cast<uint32_t>(INTERMEDIATE_RESULT_PAGE_HEADER_SIZE + tuple_count_ * sizeof(SlotInfo));
    return free_space_pointer_ > used_for_header ? free_space_pointer_ - used_for_header : 0;
  }

 private:
  struct SlotInfo {
    uint32_t offset_;
    uint32_t size_;
  };

  static constexpr uint32_t INTERMEDIATE_RESULT_PAGE_HEADER_SIZE = 8;

  char page_start_[0];
  uint32_t tuple_count_;
  uint32_t free_space_pointer_;
  SlotInfo slots_[0];
};

static_assert(sizeof(IntermediateResultPage) == 8);

}  // namespace bustub
