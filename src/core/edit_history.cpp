#include "edit_history.hpp"

namespace core
{

/**********************************************************/
void EditHistory::clear(SourceId source)
/**********************************************************/
{
  assert(source < m_sources.size());
  std::vector<Step> kept;
  size_t applied = 0;
  for (size_t i = 0; i < m_steps.size(); ++i)
  {
    Step& step = m_steps[i];
    std::erase_if(step, [source](const Change& change)
                  { return change.source == source; });
    if (!step.empty())
    {
      applied += i < m_applied ? 1 : 0;
      kept.push_back(std::move(step));
    }
  }
  m_steps = std::move(kept);
  m_applied = applied;
  m_sources[source]->sync();
}

/**********************************************************/
void EditHistory::update(uint64_t gesture)
/**********************************************************/
{
  // A widget can change its value in the frame it is clicked, so the start of a
  // gesture does not end a step. Everything before it is already stored.
  if (gesture == 0 || (m_gesture != 0 && gesture != m_gesture))
  {
    commit();
  }
  m_gesture = gesture;
}

/**********************************************************/
void EditHistory::undo()
/**********************************************************/
{
  commit();
  if (!canUndo())
  {
    return;
  }
  --m_applied;
  for (const Change& change : m_steps[m_applied])
  {
    change.apply(Direction::eUndo);
  }
}

/**********************************************************/
void EditHistory::redo()
/**********************************************************/
{
  commit();
  if (!canRedo())
  {
    return;
  }
  for (const Change& change : m_steps[m_applied])
  {
    change.apply(Direction::eRedo);
  }
  ++m_applied;
}

/**********************************************************/
void EditHistory::commit()
/**********************************************************/
{
  Step step;
  for (SourceId source = 0; source < m_sources.size(); ++source)
  {
    if (m_sources[source]->hasShrunk())
    {
      clear(source);
    }
    else if (Apply apply = m_sources[source]->takeChange())
    {
      step.push_back({source, std::move(apply)});
    }
  }
  if (step.empty())
  {
    return;
  }

  m_steps.resize(m_applied);  // A new edit replaces the undone steps
  m_steps.push_back(std::move(step));
  if (m_steps.size() > m_maxSteps)
  {
    m_steps.erase(m_steps.begin());
  }
  m_applied = m_steps.size();
}

}  // namespace core
