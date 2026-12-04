#pragma once
#include <QJsonObject>
#include <optional>

namespace NmsdkTools {
// External references only: accepting these fields never attests training or
// restores dynamic state. Keep the same policy for network and arbor archives.
inline std::optional<QString> InvalidAxoneArchiveLineageField(const QJsonObject& lineage) {
    for (auto it=lineage.constBegin();it!=lineage.constEnd();++it) {
        const auto key=it.key();
        if ((key!="run_id" && key!="source_commit" && key!="training_report_sha256" &&
             key!="source_archive_manifest_sha256" && key!="parent_training_manifest_sha256" &&
             key!="parent_training_analysis_sha256" && key!="source_input_fingerprint_sha256") || !it.value().isString()) return key;
        const auto value=it.value().toString();
        if (key=="run_id") {
            if (value.isEmpty() || value.size()>256) return key;
        } else {
            if (value.size()!=(key=="source_commit"?40:64)) return key;
            for (const auto ch:value)
                if (!((ch>='0' && ch<='9') || (ch>='a' && ch<='f'))) return key;
        }
    }
    return {};
}
}
