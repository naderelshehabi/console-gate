#ifndef CG_SESSION_JOURNAL_H
#define CG_SESSION_JOURNAL_H

#include "cg_journal.h"
#include "cg_offline_session.h"

/* Experimental integration only. The journal backend must meet all of
 * cg_journal's durability, protected-key and protected-anchor requirements.
 * The journal and session must remain alive and access must be serialized. */
cg_journal_result cg_session_journal_open(cg_journal *journal, cg_offline_session *session,
    const cg_journal_io *io, void *context, const uint8_t key[32], int64_t now_ms);

/* Explicitly provision a blank store; partial provisioning requires recovery. */
cg_journal_result cg_session_journal_create(cg_journal *journal, cg_offline_session *session,
    const cg_journal_io *io, void *context, const uint8_t key[32], int64_t now_ms,
    const cg_offline_session_snapshot *initial);

#endif
