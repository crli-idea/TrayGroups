#pragma once
#include "../common/TraySupport.h"
#include "Node.h"

namespace Config {
inline std::wstring Path(const std::wstring& directory) {
    return directory + L"\\groups.yml";
}
bool Parse(const std::wstring& text, Node& root);
bool Read(const std::wstring& path, Node& root);
bool Migrate(const std::wstring& directory);
Node Import(const std::wstring& ini);

class Transaction {
    std::wstring             path, source;
    TraySupport::PendingFile pending;
    bool                     valid, changed = false;

  public:
    Node root;
    explicit Transaction(const std::wstring& file);
    bool Valid() const { return valid; }
    bool Prepare(std::wstring& error, const Node* baseline = nullptr);
    bool Commit(std::wstring& error);
    bool Save(std::wstring& error) { return Prepare(error) && Commit(error); }
    bool Save() {
        std::wstring error;
        return Save(error);
    }
};
} // namespace Config
