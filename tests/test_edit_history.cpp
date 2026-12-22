#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "core/edit_history.hpp"

namespace
{

constexpr uint64_t kNoGesture = 0;
constexpr uint64_t kGestureA = 1;
constexpr uint64_t kGestureB = 2;

// Stands for any settings the history knows nothing about
struct DummySettings
{
  int samples = 1;
  bool wireframe = false;
  std::string mode = "PathTracing";

  bool operator==(const DummySettings&) const = default;
};

struct SettingsFixture
{
  DummySettings settings;
  int notified = 0;

  /**********************************************************/
  core::EditHistory::SourceId track(core::EditHistory& history)
  /**********************************************************/
  {
    return history.track<DummySettings>([this] { return settings; },
                                        [this](const DummySettings& value)
                                        {
                                          settings = value;
                                          ++notified;
                                        });
  }

  /**********************************************************/
  void edit(core::EditHistory& history, int samples)
  /**********************************************************/
  {
    settings.samples = samples;
    history.update(kNoGesture);
  }
};

/**********************************************************/
core::EditHistory::SourceId trackVector(core::EditHistory& history,
                                        std::vector<int>& values)
/**********************************************************/
{
  return history.trackList<int>(
      {.size = [&values] { return values.size(); },
       .read = [&values](size_t i) { return values[i]; },
       .write = [&values](size_t i, const int& value) { values[i] = value; },
       .onApplied = {}});
}

}  // namespace

// -----------------------------------------------------------------------
// A new kind of value only needs a type, a way to read it and to apply it
// -----------------------------------------------------------------------
TEST(EditHistory, undoesAndRedoesAnySettings)
{
  core::EditHistory history;
  SettingsFixture fixture;
  fixture.track(history);
  EXPECT_FALSE(history.canUndo());

  fixture.settings.wireframe = true;
  fixture.settings.mode = "Raster";
  history.update(kNoGesture);
  EXPECT_TRUE(history.canUndo());
  EXPECT_EQ(fixture.notified, 0);

  history.undo();
  EXPECT_EQ(fixture.settings, DummySettings{});
  EXPECT_EQ(fixture.notified, 1);
  EXPECT_FALSE(history.canUndo());

  history.redo();
  EXPECT_TRUE(fixture.settings.wireframe);
  EXPECT_EQ(fixture.settings.mode, "Raster");
  EXPECT_FALSE(history.canRedo());
}

TEST(EditHistory, doesNothingWithoutSteps)
{
  core::EditHistory history;
  SettingsFixture fixture;
  fixture.track(history);
  history.undo();
  history.redo();
  EXPECT_EQ(fixture.settings, DummySettings{});
  EXPECT_EQ(fixture.notified, 0);
}

// -----------------------------------------------------------------------
// Gestures
// -----------------------------------------------------------------------
TEST(EditHistory, groupsOneGestureIntoOneStep)
{
  core::EditHistory history;
  SettingsFixture fixture;
  fixture.track(history);
  for (int samples = 2; samples < 10; ++samples)
  {
    fixture.settings.samples = samples;  // Also in the first frame
    history.update(kGestureA);
  }
  fixture.settings.samples = 10;  // Also in the last frame
  history.update(kNoGesture);

  history.undo();
  EXPECT_EQ(fixture.settings.samples, 1);
  EXPECT_FALSE(history.canUndo());
  history.redo();
  EXPECT_EQ(fixture.settings.samples, 10);
}

TEST(EditHistory, separatesGesturesThatFollowDirectly)
{
  core::EditHistory history;
  SettingsFixture fixture;
  fixture.track(history);
  fixture.settings.samples = 2;
  history.update(kGestureA);
  history.update(kGestureB);
  fixture.settings.samples = 3;
  history.update(kGestureB);
  history.update(kNoGesture);

  history.undo();
  EXPECT_EQ(fixture.settings.samples, 2);
  history.undo();
  EXPECT_EQ(fixture.settings.samples, 1);
}

TEST(EditHistory, ignoresGesturesThatEndWhereTheyBegan)
{
  core::EditHistory history;
  SettingsFixture fixture;
  fixture.track(history);
  fixture.edit(history, 2);
  history.undo();

  fixture.settings.samples = 5;
  history.update(kGestureA);
  fixture.settings.samples = 1;
  history.update(kNoGesture);
  EXPECT_FALSE(history.canUndo());
  EXPECT_TRUE(history.canRedo());  // Not an edit, so redo is kept
}

TEST(EditHistory, undoStoresAnUnfinishedGestureFirst)
{
  core::EditHistory history;
  SettingsFixture fixture;
  fixture.track(history);
  fixture.settings.samples = 5;
  history.update(kGestureA);
  history.undo();
  EXPECT_EQ(fixture.settings.samples, 1);
  history.redo();
  EXPECT_EQ(fixture.settings.samples, 5);
}

// -----------------------------------------------------------------------
// Steps
// -----------------------------------------------------------------------
TEST(EditHistory, newEditDropsUndoneSteps)
{
  core::EditHistory history;
  SettingsFixture fixture;
  fixture.track(history);
  fixture.edit(history, 2);
  fixture.edit(history, 3);
  history.undo();
  fixture.edit(history, 7);
  EXPECT_FALSE(history.canRedo());

  history.undo();
  EXPECT_EQ(fixture.settings.samples, 2);
  history.undo();
  EXPECT_EQ(fixture.settings.samples, 1);
}

TEST(EditHistory, forgetsTheOldestStepsAboveTheLimit)
{
  core::EditHistory history(3);
  SettingsFixture fixture;
  fixture.track(history);
  for (int samples = 2; samples <= 6; ++samples)
  {
    fixture.edit(history, samples);
  }
  int undone = 0;
  for (; history.canUndo(); ++undone)
  {
    history.undo();
  }
  EXPECT_EQ(undone, 3);
  EXPECT_EQ(fixture.settings.samples, 3);
}

// -----------------------------------------------------------------------
// Several sources
// -----------------------------------------------------------------------
TEST(EditHistory, sharesOneOrderBetweenSources)
{
  core::EditHistory history;
  SettingsFixture fixture;
  std::vector<int> values{10, 20};
  fixture.track(history);
  trackVector(history, values);

  fixture.edit(history, 2);
  values[1] = 21;
  history.update(kNoGesture);
  fixture.edit(history, 3);

  history.undo();
  EXPECT_EQ(fixture.settings.samples, 2);
  EXPECT_EQ(values[1], 21);
  history.undo();
  EXPECT_EQ(fixture.settings.samples, 2);
  EXPECT_EQ(values[1], 20);
  history.undo();
  EXPECT_EQ(fixture.settings.samples, 1);
}

TEST(EditHistory, clearKeepsTheStepsOfOtherSources)
{
  core::EditHistory history;
  SettingsFixture fixture;
  std::vector<int> values{10};
  fixture.track(history);
  const auto list = trackVector(history, values);

  fixture.edit(history, 2);
  values[0] = 11;
  history.update(kNoGesture);
  fixture.edit(history, 3);
  values[0] = 12;
  history.update(kNoGesture);
  history.undo();
  history.undo();

  values = {50, 60};  // Another scene
  history.clear(list);
  history.update(kNoGesture);

  history.redo();
  EXPECT_EQ(fixture.settings.samples, 3);
  EXPECT_FALSE(history.canRedo());
  history.undo();
  history.undo();
  EXPECT_EQ(fixture.settings.samples, 1);
  EXPECT_FALSE(history.canUndo());
  EXPECT_EQ(values, (std::vector<int>{50, 60}));
}

// -----------------------------------------------------------------------
// Lists
// -----------------------------------------------------------------------
TEST(EditHistory, survivesListsThatGrow)
{
  core::EditHistory history;
  std::vector<int> values{10};
  trackVector(history, values);
  values[0] = 11;
  history.update(kNoGesture);

  values.resize(1000, 5);  // Reallocates, and is not a step
  history.update(kNoGesture);
  values[999] = 6;
  history.update(kNoGesture);

  history.undo();
  EXPECT_EQ(values[999], 5);
  EXPECT_EQ(values[0], 11);
  history.undo();
  EXPECT_EQ(values[0], 10);
  EXPECT_FALSE(history.canUndo());
}

TEST(EditHistory, forgetsListsThatShrink)
{
  core::EditHistory history;
  std::vector<int> values{10, 20};
  trackVector(history, values);
  values[1] = 21;
  history.update(kNoGesture);
  values.pop_back();
  history.undo();
  EXPECT_FALSE(history.canUndo());
  EXPECT_EQ(values, std::vector<int>{10});
}
