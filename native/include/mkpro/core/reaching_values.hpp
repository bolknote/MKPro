#pragma once

#include <algorithm>
#include <map>
#include <optional>
#include <string>

namespace mkpro::core {

// Facts at a point in structured source, keyed by bound storage identity.
// Each store defines a new value. At a join retain only facts true for
// every reaching definition. An absent key means unknown, never zero.
template <class Fact>
class ReachingValues {
 public:
  bool empty() const { return facts_.empty(); }
  void clear() { facts_.clear(); }
  const Fact* find(const std::string& key) const {
    const auto it = facts_.find(key);
    return it == facts_.end() ? nullptr : &it->second;
  }
  void define(const std::string& key, const std::optional<Fact>& fact) {
    if (key.empty())
      return;
    if (fact)
      facts_.insert_or_assign(key, *fact);
    else
      facts_.erase(key);
  }
  void invalidate(const std::string& name) {
    facts_.erase(name);
    const auto prefix = name + "[";
    auto it = facts_.lower_bound(prefix);
    while (it != facts_.end() && it->first.starts_with(prefix))
      it = facts_.erase(it);
  }
  void intersect(const ReachingValues& other) {
    std::erase_if(facts_, [&](const auto& entry) {
      const auto* rhs = other.find(entry.first);
      return !rhs || *rhs != entry.second;
    });
  }

 private:
  std::map<std::string, Fact> facts_;
};

} // namespace mkpro::core
