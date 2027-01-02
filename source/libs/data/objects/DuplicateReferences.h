#ifndef DUPLICATEREFERENCES_H
#define DUPLICATEREFERENCES_H

#include <uuid.h>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Object;

// Points the references between objects duplicated together, by joints and marked script fields, at the copies.
// A copy's references inside its own tree are already its own, so only those into another source move.
class DuplicateReferences {
public:
  // copy is the duplicate just made of source, with the same tree shape.
  void add(const Object& source, const std::shared_ptr<Object>& copy);

  // Call once, after the last add.
  void retarget() const;

private:
  void mapTree(const Object& source, const std::shared_ptr<Object>& copy);

  void retargetObject(const Object& object) const;

  std::unordered_map<uuids::uuid, uuids::uuid> m_copies;
  std::unordered_map<std::string, std::string> m_copiesByText;
  std::unordered_set<uuids::uuid> m_made;
  // Every copied object, since a later op may move one out from under its copy's root.
  std::vector<std::shared_ptr<Object>> m_copied;
};

#endif //DUPLICATEREFERENCES_H
