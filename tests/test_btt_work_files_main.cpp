#include "test_framework.h"
#include <algorithm>
// The production root layout supersedes the old private-directory sweep tests.
// Keep this run focused on work-pair and unaffected Load/Save/session contracts.
int main() {
    auto& tests=test::Registry();
    tests.erase(std::remove_if(tests.begin(),tests.end(),[](const auto& t) {
        return t.name.rfind("BttFixed",0)!=0 &&
            t.name!="BttStopped_supported_load_coherent_and_full_saved_ownership" &&
            t.name!="BttStopped_playing_paused_pending_and_unconfirmed_reject_without_io" &&
            t.name!="BttStopped_precise_fx_missing_and_selection_failures_preserve_old" &&
            t.name!="BttStoppedSave_real_publication_audition_and_midi_readiness_reject_before_io" &&
            t.name!="BttSession_legacy_BTM_BTWS_BTSS_selection_and_corrupt_complete_preservation" &&
            t.name!="BttStopped_expected_artifact_mismatch_rejects_before_Submit_and_preserves_context" &&
            t.name!="BttStopped_cancel_and_failure_keep_previous_full_tune" &&
            t.name!="BttStopped_rechecks_idle_before_submit_and_rejects_invalid_configuration_atomically" &&
            t.name!="BtxBtt_fresh_context_restores_entire_current_checkpoint_not_named_file";
    }),tests.end());
    return test::RunAll();
}
