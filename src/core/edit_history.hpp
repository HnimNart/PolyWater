#pragma once

#include <algorithm>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace core
{

/**
 * @brief Undo and redo for values that are edited in place.
 *
 * The history keeps a copy of every tracked value. When a gesture ends, it
 * compares the values with the copies, and stores what differs as one step. The
 * code that edits the values does not have to report anything.
 *
 * To support a new kind of value, track() it. All kinds share one undo order.
 */
class EditHistory
{
public:
  using SourceId = size_t;

  // A list of values. The callbacks must look up the values on every call,
  // because the list may be reallocated.
  template <std::equality_comparable T> struct List
  {
    std::function<size_t()> size;
    std::function<T(size_t)> read;
    std::function<void(size_t, const T&)> write;
    std::function<void()> onApplied;  // After all writes of an undo or redo
    std::function<uint64_t()> revision{};  // Optional, saves comparing the list
    // Optional, replaces `count` values from `first` on. Makes adding and
    // removing values a step. Without it, adding some at the end is no step,
    // and removing some forgets all steps of the list.
    std::function<void(size_t first, size_t count, const std::vector<T>&)>
        splice{};
  };

  explicit EditHistory(size_t maxSteps = 200) : m_maxSteps(maxSteps) {}

  // --- Setup ---
  /**
   * @brief Tracks a single value. T must hold everything undo has to restore.
   * @param apply Stores a value and notifies whoever depends on it.
   * @param revision Optional, saves reading the value while it stays the same.
   */
  template <std::equality_comparable T>
  SourceId track(std::function<T()> read, std::function<void(const T&)> apply,
                 std::function<uint64_t()> revision = {});

  // Tracks every value of a list on its own.
  template <std::equality_comparable T> SourceId trackList(List<T> list);

  // Forgets the steps of one source. Call when its values were replaced.
  void clear(SourceId source);

  // --- Recording ---
  /**
   * @brief Call once per frame, after the edits.
   * @param gesture Identifies what is being dragged or typed in, 0 if nothing.
   * All edits made while it stays the same are one step.
   */
  void update(uint64_t gesture);

  // --- Undo and redo ---
  void undo();
  void redo();
  [[nodiscard]] bool canUndo() const noexcept { return m_applied > 0; }
  [[nodiscard]] bool canRedo() const noexcept
  {
    return m_applied < m_steps.size();
  }

private:
  enum class Direction : uint8_t
  {
    eUndo,
    eRedo
  };
  using Apply = std::function<void(Direction)>;

  class ISource
  {
  public:
    virtual ~ISource() = default;
    // Accepts the current values without a step
    virtual void sync() = 0;
    // True if values were removed, so that older steps may not fit any more
    [[nodiscard]] virtual bool hasShrunk() const = 0;
    // Returns what changed since the last call, or nothing
    virtual Apply takeChange() = 0;
  };

  template <typename T> class ListSource;

  struct Change
  {
    SourceId source;
    Apply apply;
  };
  using Step = std::vector<Change>;

  void commit();

  std::vector<std::unique_ptr<ISource>> m_sources;
  std::vector<Step> m_steps;
  size_t m_applied = 0;  // The steps after these were undone
  size_t m_maxSteps;
  uint64_t m_gesture = 0;
};

// ---------------------------------------------------------------------------
// Implementation
// ---------------------------------------------------------------------------
template <typename T>
class EditHistory::ListSource final : public EditHistory::ISource
{
public:
  /**********************************************************/
  explicit ListSource(List<T> list) : m_list(std::move(list))
  /**********************************************************/
  {
    sync();
  }

  /**********************************************************/
  void sync() override
  /**********************************************************/
  {
    m_known.clear();
    appendNew();
    m_revision = currentRevision();
  }

  /**********************************************************/
  [[nodiscard]] bool hasShrunk() const override
  /**********************************************************/
  {
    return !m_list.splice && m_list.size() < m_known.size();
  }

  /**********************************************************/
  Apply takeChange() override
  /**********************************************************/
  {
    const std::optional<uint64_t> revision = currentRevision();
    if (revision && revision == m_revision)
    {
      return {};
    }
    m_revision = revision;
    if (m_list.splice && m_list.size() != m_known.size())
    {
      return takeResize();
    }

    std::vector<Item> items;
    for (size_t i = 0; i < m_known.size(); ++i)
    {
      T value = m_list.read(i);
      if (!(value == m_known[i]))
      {
        items.push_back({i, m_known[i], value});
      }
      // Also if equal, because T may hold more than it compares
      m_known[i] = std::move(value);
    }
    appendNew();
    if (items.empty())
    {
      return {};
    }
    // The history owns this source and all steps, so `this` stays valid
    return [this, items = std::move(items)](Direction direction)
    { apply(items, direction); };
  }

private:
  struct Item
  {
    size_t index;
    T before;
    T after;
  };

  // The part of the list that differs, after its size changed
  struct Resize
  {
    size_t first;
    std::vector<T> before;
    std::vector<T> after;
  };

  /**********************************************************/
  Apply takeResize()
  /**********************************************************/
  {
    std::vector<T> values;
    values.reserve(m_list.size());
    for (size_t i = 0; i < m_list.size(); ++i)
    {
      values.push_back(m_list.read(i));
    }

    const size_t common = std::min(values.size(), m_known.size());
    size_t first = 0;
    while (first < common && values[first] == m_known[first])
    {
      ++first;
    }
    size_t same = 0;  // At the end
    while (same < common - first && values[values.size() - 1 - same] ==
                                        m_known[m_known.size() - 1 - same])
    {
      ++same;
    }
    Resize resize{.first = first,
                  .before = {m_known.begin() + first, m_known.end() - same},
                  .after = {values.begin() + first, values.end() - same}};
    m_known = std::move(values);
    return [this, resize = std::move(resize)](Direction direction)
    { apply(resize, direction); };
  }

  /**********************************************************/
  void apply(const Resize& resize, Direction direction)
  /**********************************************************/
  {
    const bool undo = direction == Direction::eUndo;
    const std::vector<T>& current = undo ? resize.after : resize.before;
    const std::vector<T>& wanted = undo ? resize.before : resize.after;
    m_list.splice(resize.first, current.size(), wanted);

    const auto begin = m_known.begin() + resize.first;
    m_known.erase(begin, begin + current.size());
    m_known.insert(m_known.begin() + resize.first, wanted.begin(),
                   wanted.end());
    for (size_t i = 0; i < wanted.size(); ++i)
    {
      m_known[resize.first + i] = m_list.read(resize.first + i);
    }
    finishApply();
  }

  /**********************************************************/
  void apply(const std::vector<Item>& items, Direction direction)
  /**********************************************************/
  {
    for (const Item& item : items)
    {
      m_list.write(item.index,
                   direction == Direction::eUndo ? item.before : item.after);
      m_known[item.index] = m_list.read(item.index);
    }
    finishApply();
  }

  /**********************************************************/
  void finishApply()
  /**********************************************************/
  {
    if (m_list.onApplied)
    {
      m_list.onApplied();
    }
    m_revision = currentRevision();
  }

  /**********************************************************/
  void appendNew()
  /**********************************************************/
  {
    const size_t size = m_list.size();
    while (m_known.size() < size)
    {
      m_known.push_back(m_list.read(m_known.size()));
    }
  }

  /**********************************************************/
  [[nodiscard]] std::optional<uint64_t> currentRevision() const
  /**********************************************************/
  {
    return m_list.revision ? std::optional(m_list.revision()) : std::nullopt;
  }

  List<T> m_list;
  std::vector<T> m_known;  // Values after the last step
  std::optional<uint64_t> m_revision;
};

/**********************************************************/
template <std::equality_comparable T>
EditHistory::SourceId EditHistory::track(std::function<T()> read,
                                         std::function<void(const T&)> apply,
                                         std::function<uint64_t()> revision)
/**********************************************************/
{
  return trackList<T>(
      {.size = [] { return size_t{1}; },
       .read = [read = std::move(read)](size_t) { return read(); },
       .write = [apply = std::move(apply)](size_t, const T& value)
       { apply(value); },
       .onApplied = {},
       .revision = std::move(revision)});
}

/**********************************************************/
template <std::equality_comparable T>
EditHistory::SourceId EditHistory::trackList(List<T> list)
/**********************************************************/
{
  assert(list.size && list.read && list.write);
  m_sources.push_back(std::make_unique<ListSource<T>>(std::move(list)));
  return m_sources.size() - 1;
}

}  // namespace core
