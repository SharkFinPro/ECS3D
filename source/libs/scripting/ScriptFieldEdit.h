#ifndef SCRIPTFIELDEDIT_H
#define SCRIPTFIELDEDIT_H

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

namespace scripting {
  // The names one exposed field answers to.
  struct FieldNames {
    std::string name;
    std::vector<std::string> formerNames;
  };

  // A copy of a saved or edited field array with each entry under a former name renamed to its field. An entry
  // is dropped when the array already has the field's current name, or an earlier declared former name of it.
  [[nodiscard]] nlohmann::json renameFormerFields(const nlohmann::json& fields,
                                                  const std::vector<FieldNames>& exposed);

  // Why one field of a script edit cannot be written to the live instance. Empty means it can.
  // cachedType is the type the instance actually exposes for that field name, or nullptr when the
  // instance exposes no such field. exposed is the instance's description of it, which a list or struct is
  // checked against. Kept free of any CLR dependency so it can be tested headless.
  [[nodiscard]] std::string rejectFieldEdit(const nlohmann::json& field, const std::string* cachedType,
                                            const nlohmann::json* exposed = nullptr);

  // The same for a saved value being restored. Only the outer shape of a list or struct is checked, because the
  // bridge falls back part by part.
  [[nodiscard]] std::string rejectSavedField(const nlohmann::json& field, const std::string* cachedType);
}

#endif //SCRIPTFIELDEDIT_H
