/** @file lp0_codec.h
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_codec.h.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: Zephyr, tinycrypt and lorawan_tools includes replaced by
 * lp0_port.h; nothing else.
 *
 * @brief Versioned LP0 discovery, opaque DATA and save-receipt codecs
 *
 * @par
 * COPYRIGHT NOTICE: (c) 2026 DEWESoft RealTime. All rights reserved.
 */

/**
 * @file
 * @brief Encode bounded offload messages without performing radio or storage operations
 * @defgroup lp0_codec LP0 codecs
 * @ingroup networking
 * @{
 */
#ifndef APP_LP0_CODEC_H_
#define APP_LP0_CODEC_H_

#include "lp0_crypto.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lp0_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/** LP0 wire version with CAD wake preambles and station STATUS broadcasts. */
#define LP0_CODEC_VERSION              6U
/** Custom discovery port; all discovery and STATUS kinds use deployment-derived CMAC. */
#define LP0_CODEC_DISCOVERY_PORT       33U
/** Custom DATA port carrying fragments of complete encrypted device frames. */
#define LP0_CODEC_DATA_PORT            29U
/** Dedicated protocol-control port; existing command port 34 is unchanged. */
#define LP0_CODEC_CONTROL_PORT         35U
/** Public application envelope: magic/version, kind and four-byte session ID. */
#define LP0_CODEC_HEADER_SIZE          9U
/** Local record staging capacity; wire bodies have a separate bound. */
#define LP0_CODEC_BODY_MAX             (LORA_MAX_FRAME_SIZE - LORAWAN_FRAME_OVERHEAD - LP0_CODEC_HEADER_SIZE)
/** Maximum complete records per frame, also bounded by radio bytes. */
#define LP0_CODEC_RECORD_MAX           32U
/** Legacy local helper size; not accepted by the window wire protocol. */
#define LP0_CODEC_ACK_SIZE             3U
/** Maximum slots admitted in one saved-frame window. */
#define LP0_CODEC_WINDOW_MAX           5U
/** Local plaintext staging metadata; not the LP0 v5 DATA wire descriptor. */
#define LP0_CODEC_WINDOW_HEADER_SIZE   5U
/** Window receipt: identity, length, saved bitmap and stop flag. */
#define LP0_CODEC_WINDOW_ACK_SIZE      5U
/** Separate receipt request: identity and declared window length. */
#define LP0_CODEC_RECEIPT_REQUEST_SIZE 3U
/** Authenticated support for whole-frame receipts without persistent record IDs. */
#define LP0_CODEC_CAP_FRAME_ACK        1U
/** Authenticated support for five-slot saved-frame windows. */
#define LP0_CODEC_CAP_WINDOW_ACK       4U
/** Authenticated support for selecting a temporary RF profile. */
#define LP0_CODEC_CAP_HANDOVER         2U
/** DISCOVER body including its 16-byte CMAC, excluding the custom radio header. */
#define LP0_CODEC_DISCOVER_SIZE        54U
/** Context-bound OFFER/SELECT body including CMAC, excluding the custom radio header. */
#define LP0_CODEC_SELECTION_SIZE       53U
/** ACCEPT additionally carries the complete profile and post-ACCEPT switch delay. */
#define LP0_CODEC_ACCEPT_SIZE          66U

/** Maximum plaintext record bytes in one immutable slot. */
#define LP0_CODEC_RECORD_BYTES_MAX      228U
/** Maximum complete encrypted device frame. */
#define LP0_CODEC_INNER_MAX             LORA_MAX_FRAME_SIZE
/** STATUS bytes around the inner frame: header, counter, sender EUI, length and CMAC. */
#define LP0_CODEC_STATUS_OVERHEAD       32U
/** Largest complete encrypted status frame carried by one STATUS broadcast. */
#define LP0_CODEC_STATUS_INNER_MAX      (LP0_CODEC_FRAME_BODY_MAX - LP0_CODEC_STATUS_OVERHEAD)
/** Maximum ciphertext bytes carried by one DATA fragment. */
#define LP0_CODEC_FRAGMENT_MAX          212U
/** Public session envelope including its transport counter. */
#define LP0_CODEC_TRANSPORT_HEADER_SIZE 11U
/** Maximum body in an authenticated custom frame. */
#define LP0_CODEC_FRAME_BODY_MAX        220U
/** Public inner-frame descriptor: complete frame length. */
#define LP0_CODEC_DESCRIPTOR_SIZE       1U
/** Message kinds. Existing port-34 command kinds are handled by their own codec. */
enum lp0_codec_kind {
	LP0_CODEC_DISCOVER = 1, /**< Fresh tracker request. */
	LP0_CODEC_OFFER =
		2,          /**< Station identity, readiness and session ID, before channel scan. */
	LP0_CODEC_DATA = 3, /**< One authenticated fragment of an immutable encrypted frame. */
	LP0_CODEC_SAVE_ACK = 8,    /**< Cumulative saved-frame bitmap for one window. */
	LP0_CODEC_SELECT = 9,      /**< Tracker selection of one exact offer. */
	LP0_CODEC_ACCEPT = 10,     /**< Selected station supplies its final profile or defers. */
	LP0_CODEC_LINK_PROBE = 11, /**< Tracker proves reception on the selected profile. */
	LP0_CODEC_LINK_READY = 12, /**< Station confirms the selected link. */
	LP0_CODEC_FINISH = 13,     /**< Tracker announces complete or partial completion. */
	LP0_CODEC_RECEIPT_REQUEST = 15, /**< Tracker requests a lost window receipt. */
	LP0_CODEC_FINISH_ACK = 14,      /**< Station echoes the completion status. */
	LP0_CODEC_STATUS = 16,          /**< Station status broadcast to every listening station. */
};

/** Station STATUS broadcast; the inner frame stays encrypted with the sender's device keys. */
struct lp0_codec_status {
	uint16_t counter;       /**< Sender's durably reserved 16-bit TX counter. */
	uint8_t station_eui[8]; /**< Sending station, nonzero. */
	const uint8_t *inner;   /**< Complete encrypted device frame; borrowed, never copied. */
	size_t inner_length;    /**< LORAWAN_FRAME_OVERHEAD through LP0_CODEC_STATUS_INNER_MAX. */
};

/** OFFER/ACCEPT readiness; neither value confirms a saved DATA frame. */
enum lp0_codec_readiness {
	LP0_CODEC_READY = 0, /**< Reservation is available to this authenticated request. */
	LP0_CODEC_BUSY = 1,  /**< Cannot select this OFFER, or selected channel search deferred. */
};

/** Completion status; terminal controls never confirm or revoke records. */
enum lp0_codec_completion {
	LP0_CODEC_COMPLETE = 0, /**< Snapshot completed successfully. */
	LP0_CODEC_PARTIAL = 1,  /**< Visit ended with unconfirmed or unavailable records. */
};

/** LoRa profile bytes are protocol values, not driver enum values. */
struct lp0_codec_profile {
	uint32_t frequency_hz;     /**< Nonzero symmetric offload frequency; controller qualifies
				      legality. */
	uint16_t preamble_symbols; /**< Nonzero LoRa preamble length. */
	uint8_t bandwidth;         /**< Zero, one or two for 125, 250 or 500 kHz. */
	uint8_t spreading_factor;  /**< SF5 through SF12. */
	uint8_t coding_rate;       /**< One through four for 4/5 through 4/8. */
	int8_t power_dbm;  /**< Requested signed power; controller checks board/region limits. */
	uint8_t sync_word; /**< Shared LoRa sync word, copied without driver reinterpretation. */
};

/** Discovery context plus station identity; only positive ACCEPT supplies RF fields. */
struct lp0_codec_discovery {
	enum lp0_codec_kind kind;  /**< DISCOVER, OFFER, SELECT or ACCEPT. */
	uint8_t station_nonce[16]; /**< Fresh station reservation challenge, absent in DISCOVER. */
	uint16_t counter;          /**< Current sender's durably reserved 16-bit TX counter. */
	uint8_t station_count;     /**< Authenticated response count, one through 255. */
	uint32_t response_window_ms; /**< Exact tracker OFFER window, echoed through context. */
	uint16_t capabilities;       /**< FRAME_ACK and WINDOW_ACK required; HANDOVER optional.
				      */
	uint8_t tracker_eui[8];      /**< Intended tracker, echoed from DISCOVER. */
	uint8_t request[16];         /**< Fresh, nonzero request nonce, echoed unchanged. */
	uint8_t station_eui[8];      /**< Selected/offering station, never repeated in DATA. */
	uint32_t session_id;         /**< Station-assigned nonzero ID; UINT32_MAX wraps to one. */
	uint8_t slot;                /**< Station response slot, zero through 254. */
	enum lp0_codec_readiness readiness; /**< BUSY OFFER or negative ACCEPT; never SELECT. */
	struct lp0_codec_profile profile;   /**< Only positive ACCEPT carries a profile. */
	uint16_t switch_delay_ms; /**< Positive ACCEPT delay 1..60000 ms; zero in other kinds. */
};

/** Borrowed complete application message. No send-state byte is transmitted. */
struct lp0_codec_record {
	uint32_t timestamp;  /**< Original timestamp, used only inside DATA records. */
	const uint8_t *data; /**< Application ID, length and payload; unchanged during encoding. */
	size_t length;       /**< Two through 255 bytes, exactly data[1]+2. */
	uint8_t port;        /**< Application port one through 32. */
};

/** Immutable authenticated DATA window metadata. */
struct lp0_codec_window {
	uint16_t id;    /**< Nonzero identity, not reused within a session. */
	uint8_t slot;   /**< Zero-based slot below length. */
	uint8_t length; /**< Declared number of slots, one through five. */
	bool ack_req;   /**< Request a bitmap after admitted saves settle. */
};

/** Immutable correlation for one DATA transmission, retained until its result is settled. */
struct lp0_codec_frame_ref {
	uint16_t window_id;    /**< Expected nonzero window identity for bitmap receipts. */
	uint8_t window_length; /**< Expected declared window length. */
	uint8_t count;         /**< Local whole-record count, never transmitted. */
	uint16_t counter;      /**< Original DATA LoRaWAN counter, retained for replay. */
};

/** Validated whole-frame receipt; positive positions match local DATA record order. */
struct lp0_codec_receipt {
	uint16_t window_id;    /**< Authenticated window identity. */
	uint8_t window_length; /**< Authenticated declared window length. */
	uint8_t saved_slots;   /**< One saved bit for each complete DATA slot. */
	uint32_t positions;    /**< All mapped positions for saved=true, otherwise zero. */
	bool saved;            /**< This attempt's complete write and close succeeded. */
	bool stop; /**< Stop after settling saved records, including storage or weak-link stops. */
};

/** Caller-owned session snapshot. Codecs never allocate, extend or mutate its lifetime. */
struct lp0_codec_session {
	uint8_t uplink[16];   /**< Tracker-to-station authentication key. */
	uint8_t downlink[16]; /**< Station-to-tracker authentication key. */
	uint8_t address[4];   /**< Authenticated tracker DevAddr; no payload credentials. */
	uint32_t session_id;  /**< Selected ID; its reuse requires a fresh discovery nonce. */
	bool station;         /**< True locally at the selected station, false at the tracker. */
	uint16_t tx_counter;  /**< Last consumed local TX counter, anchored to selection. */
	uint16_t rx_counter;  /**< Last admitted peer RX counter, anchored to selection. */
	int64_t deadline_ms;  /**< Exclusive current receive/progress deadline; no codec refreshes
				 it. */
};

/** Owned public control bytes or opaque ciphertext from an authenticated frame. */
struct lp0_codec_frame {
	struct lp0_codec_window window; /**< Valid for DATA and RECEIPT_REQUEST. */
	uint8_t inner_length;           /**< Complete inner-frame length for DATA. */
	uint8_t fragment;               /**< Zero-based ciphertext fragment index. */
	uint8_t fragments;              /**< Canonical fragment count, one or two. */
	enum lp0_codec_kind kind;       /**< Exact expected kind, never a port-34 command. */
	uint16_t counter; /**< Peer counter; commit only after successful admission. */
	size_t length;    /**< Valid bytes in body. */
	uint8_t body[LP0_CODEC_BODY_MAX]; /**< Opaque ciphertext fragment for DATA, otherwise public
					     control bytes without the transport envelope. */
	struct lp0_codec_receipt receipt; /**< Valid only for SAVE_ACK, otherwise zero. */
};

/** One bounded incomplete inner frame; zero-initialize at each session/window boundary. */
struct lp0_codec_reassembly {
	uint16_t window; /**< Retained public window ID. */
	uint8_t slot;    /**< Retained logical slot. */
	uint8_t length;  /**< Expected complete inner length. */
	bool pending;    /**< Fragment zero of a two-fragment frame has arrived. */
	uint8_t bytes[LP0_CODEC_INNER_MAX]; /**< Opaque encrypted bytes only. */
};

/**
 * @brief Assemble canonically split ciphertext after outer authentication.
 * @param assembly Session-owned state, cleared on cancellation/window change.
 * @param frame Successfully authenticated DATA fragment.
 * @param out Nonoverlapping complete-frame output with LP0_CODEC_INNER_MAX capacity.
 * @param length Complete length on success, zero otherwise.
 * @return Zero for a complete frame, -EAGAIN after its first fragment, or a negative shape/
 * correlation error. A first fragment replaces unfinished state; an orphan second never starts it.
 * @warning Only call after admitting the frame's fresh transport counter. Does not verify the
 * device MIC, decrypt bytes, persist data or authorize a save receipt.
 */
int32_t lp0_codec_reassemble(struct lp0_codec_reassembly *assembly,
			     const struct lp0_codec_frame *frame, uint8_t out[LP0_CODEC_INNER_MAX],
			     size_t *length);

/**
 * @brief Compute a session-bound identity for an immutable encrypted device frame.
 * @param session Selected session with derived event keys; deadline may have expired.
 * @param records Inner length followed by the complete encrypted frame.
 * @param length Readable bytes, at most LP0_CODEC_DESCRIPTOR_SIZE plus LP0_CODEC_INNER_MAX.
 * @param identity Writable sixteen-byte CMAC; zeroed on failure.
 * @retval 0 Identity computed without retaining the payload or changing counters.
 * @return Negative argument, length or cryptographic error. Does not parse the inner frame.
 * @warning Match window and slot separately; ACK_REQ is deliberately excluded.
 */
int32_t lp0_codec_data_identity(const struct lp0_codec_session *session, const uint8_t *records,
				size_t length, uint8_t identity[16]);

/**
 * @brief Prefix local staging metadata to complete plaintext port-29 records.
 * @warning This helper does not produce an LP0 v5 wire DATA fragment.
 * @param window Nonzero identity, valid slot and declared length one through five.
 * @param records Complete encoded records, borrowed for this call.
 * @param records_length Readable record bytes.
 * @param out Destination; may overlap records through memmove.
 * @param capacity Writable destination bytes.
 * @param length Output bytes, zero on rejection.
 * @retval 0 Metadata and complete records encoded.
 * @return Negative argument, record-validation or capacity error.
 */
int32_t lp0_codec_window_data_encode(const struct lp0_codec_window *window, const uint8_t *records,
				     size_t records_length, uint8_t *out, size_t capacity,
				     size_t *length);

/**
 * @brief Validate an LP0 DATA fragment body and borrow its descriptor and ciphertext.
 * @warning This checks structure only; the caller must authenticate the transport envelope.
 * @param body Public window/fragment metadata followed by opaque encrypted bytes.
 * @param length Readable bytes including metadata.
 * @param window Validated metadata output, cleared on failure.
 * @param records Borrowed fragment index, count, descriptor and ciphertext; NULL on failure.
 * @param records_length Bytes borrowed through records, zero on failure.
 * @retval 0 Metadata and canonical fragment length validated without decryption.
 * @return Negative argument or malformed-body error.
 */
int32_t lp0_codec_window_data_view(const uint8_t *body, size_t length,
				   struct lp0_codec_window *window, const uint8_t **records,
				   size_t *records_length);

/**
 * @brief Encode a cumulative saved-frame bitmap after storage results settle.
 * @param window_id Nonzero immutable window identity.
 * @param window_length Declared slots, one through five.
 * @param saved_slots Only completed write-and-close slots; unused bits must be zero.
 * @param stop Stop the visit after processing saved bits.
 * @param out Writable nonoverlapping destination.
 * @param capacity Destination capacity.
 * @param length Output bytes, zero on rejection.
 * @retval 0 Window receipt encoded; no flash flags changed.
 * @return Negative argument or capacity error.
 */
int32_t lp0_codec_window_ack_encode(uint16_t window_id, uint8_t window_length, uint8_t saved_slots,
				    bool stop, uint8_t *out, size_t capacity, size_t *length);

/**
 * @brief Validate and correlate an authenticated window bitmap.
 * @param body Authenticated receipt bytes.
 * @param length Readable body bytes.
 * @param expected Immutable window identity and declared length; record count ignored.
 * @param receipt Output cleared on failure; positions remains zero for a window receipt.
 * @retval 0 Bitmap matches the exact outstanding window.
 * @return Negative argument or malformed/correlation error.
 */
int32_t lp0_codec_window_ack_decode(const uint8_t *body, size_t length,
				    const struct lp0_codec_frame_ref *expected,
				    struct lp0_codec_receipt *receipt);

/**
 * @brief Encode a bounded fallback request for the current window receipt.
 * @param window_id Nonzero immutable window identity.
 * @param window_length Declared slots, one through five.
 * @param out Writable destination.
 * @param capacity Destination capacity.
 * @param length Output bytes, zero on rejection.
 * @retval 0 Request encoded; caller owns retry and timeout limits.
 * @return Negative argument or capacity error.
 */
int32_t lp0_codec_receipt_request_encode(uint16_t window_id, uint8_t window_length, uint8_t *out,
					 size_t capacity, size_t *length);

/**
 * @brief Concatenate complete records in the normal port-29 format.
 * @param[in] records One through LP0_CODEC_RECORD_MAX borrowed records.
 * @param count Number of records; application bytes remain unchanged.
 * @param[out] out Nonoverlapping destination, valid only on success.
 * @param capacity Writable bytes; the DATA body limit also applies.
 * @param[out] length Required byte count, zero on failure.
 * @retval 0 All complete records were encoded without IDs or send flags.
 * @retval -EMSGSIZE Records exceed the destination or DATA limit.
 * @retval -EINVAL An argument or application record is invalid.
 */
int32_t lp0_codec_data_encode(const struct lp0_codec_record *records, size_t count, uint8_t *out,
			      size_t capacity, size_t *length);

/**
 * @brief Validate normal port-29 record boundaries without interpreting application fields.
 * @param[in] body Nonempty DATA body containing complete records.
 * @param length Readable bytes, bounded by LP0_CODEC_BODY_MAX.
 * @param[out] count Required local record count, zero on failure; never sent in an ACK.
 * @retval 0 The entire body contains one through LP0_CODEC_RECORD_MAX complete records.
 * @retval -EBADMSG Invalid framing, record count or body size.
 * @retval -EINVAL A required pointer is NULL.
 */
int32_t lp0_codec_data_view(const uint8_t *body, size_t length, uint8_t *count);

/**
 * @brief Decode borrowed views of complete normal port-29 records.
 * @param[in] body Nonempty DATA bytes, retained by the caller while views are used.
 * @param length Readable bytes, bounded by LP0_CODEC_BODY_MAX.
 * @param[out] records Caller-owned view array; discard partial output on failure.
 * @param capacity Number of writable view slots.
 * @param[out] count Required record count, zero on failure.
 * @retval 0 Every record was decoded without interpreting application payload fields.
 * @retval -EMSGSIZE The view array is too small.
 * @return Otherwise, a negative argument or malformed-body error.
 */
int32_t lp0_codec_records_decode(const uint8_t *body, size_t length,
				 struct lp0_codec_record *records, size_t capacity, size_t *count);

/**
 * @brief Encode a legacy local whole-frame result; not used by the window wire protocol.
 * @param[in] reference Exact counter and local record count belonging to this storage attempt.
 * @param[in] saved True only after complete write and close were confirmed.
 * @param[in] stop End the visit after settling saved records; required when saved is false.
 * @param[out] out Nonoverlapping ACK body destination, valid only on success.
 * @param[in] capacity Writable bytes in out.
 * @param[out] length Bytes written, zero on failure.
 * @retval 0 Three-byte whole-frame result encoded; no record IDs or bitmap are sent.
 * @return Negative argument or capacity error.
 * @warning Caller must retain this attempt's metadata through asynchronous completion.
 */
int32_t lp0_codec_ack_encode(const struct lp0_codec_frame_ref *reference, bool saved, bool stop,
			     uint8_t *out, size_t capacity, size_t *length);

/**
 * @brief Decode a legacy local whole-frame result; not used by the window wire protocol.
 * @param[in] body Authenticated SAVE_ACK body; never pass an unauthenticated candidate.
 * @param[in] length Readable body bytes.
 * @param[in] expected Current DATA counter and locally retained record count.
 * @param[out] receipt Cleared on failure; positive positions cover every mapped record on save.
 * @retval 0 Exact frame/status validated, including unsaved or saved-plus-stop results.
 * @retval -EBADMSG Wrong DATA counter, invalid status or malformed length.
 * @retval -EINVAL A pointer or expected local record count is invalid.
 * @warning Event/peer/deadline authentication is separate. This never commits flash flags.
 */
int32_t lp0_codec_ack_decode(const uint8_t *body, size_t length,
			     const struct lp0_codec_frame_ref *expected,
			     struct lp0_codec_receipt *receipt);

/**
 * @brief Encode a complete CMAC-authenticated discovery or selection body.
 * @param[in] message Valid discovery/selection transcript.
 * @param[in] auth Cluster master key and tracker DevAddr used in the custom frame header.
 * @param[out] out Nonoverlapping destination, valid only on success.
 * @param[in] capacity Writable bytes in out.
 * @param[out] length Bytes written, zero on failure.
 * @retval 0 Body and retained request context signed with direction, port and tracker address.
 * @return Negative argument, unsupported-field, capacity or cryptographic error.
 * @warning Caller reserves fresh counters/nonces and owns admission/timers; no state is changed.
 */
int32_t lp0_codec_discovery_encode(const struct lp0_codec_discovery *message,
				   const struct lp0_link_key *auth, uint8_t *out, size_t capacity,
				   size_t *length);

/**
 * @brief Authenticate discovery using the candidate tracker address and cluster master key.
 * @param[in] body Complete custom discovery body, including CMAC.
 * @param[in] length Readable body bytes.
 * @param[in] auth Cluster master key with DevAddr copied from the untrusted received header.
 * @param[in] request Live authenticated/local discovery context for compact replies; NULL is
 * allowed only when decoding DISCOVER. Its omitted identity, nonce, count and capabilities are
 * included in the reply CMAC.
 * @param[out] message Decoded fields on success, cleared on every rejection.
 * @retval 0 Wire version, contextual CMAC, capabilities and field bounds are valid.
 * @return Negative argument, version, authentication or malformed-body error.
 * @warning Address becomes authenticated only on success. Match the live request/offer separately
 * before admitting a peer or changing RF settings; this function reserves no station state.
 */
int32_t lp0_codec_discovery_decode(const uint8_t *body, size_t length,
				   const struct lp0_link_key *auth,
				   const struct lp0_codec_discovery *request,
				   struct lp0_codec_discovery *message);

/**
 * @brief Encode a CMAC-authenticated STATUS broadcast body.
 * @param[in] status Sender identity, counter and inner frame to carry unchanged.
 * @param[in] auth Cluster master key and the sender's DevAddr used in the custom frame header.
 * @param[out] out Nonoverlapping destination, valid only on success.
 * @param[in] capacity Writable bytes in out.
 * @param[out] length Bytes written, zero on failure.
 * @retval 0 Body signed with the STATUS key, port, sender address and complete length.
 * @return Negative argument, capacity or cryptographic error.
 * @warning Caller reserves the counter. No replay state exists: receivers save every valid copy
 * and duplicates are removed downstream by sender EUI and counter.
 */
int32_t lp0_codec_status_encode(const struct lp0_codec_status *status,
				const struct lp0_link_key *auth, uint8_t *out, size_t capacity,
				size_t *length);

/**
 * @brief Authenticate a STATUS broadcast with the sender address from its custom header.
 * @param[in] body Complete custom STATUS body, including CMAC.
 * @param[in] length Readable body bytes.
 * @param[in] auth Cluster master key with DevAddr copied from the untrusted received header.
 * @param[out] status Decoded fields on success, cleared on every rejection; inner points into body.
 * @retval 0 Version, kind, length, sender EUI and CMAC are valid.
 * @retval -EACCES The CMAC does not match.
 * @return Another negative argument, version or malformed-body error.
 * @warning The inner frame is neither decrypted nor checked against its own MIC.
 */
int32_t lp0_codec_status_decode(const uint8_t *body, size_t length, const struct lp0_link_key *auth,
				struct lp0_codec_status *status);

/**
 * @brief Match OFFER to DISCOVER, SELECT to OFFER, or ACCEPT to SELECT within a live window.
 * @param[in] expected Owned current request/offer/selection, already authenticated or locally
 * built.
 * @param[in] received Authenticated candidate, with the same tracker DevAddr checked by caller.
 * @param[in] now_ms Current monotonic uptime, nonnegative.
 * @param[in] deadline_ms Exclusive original window deadline; never extended here.
 * @retval 0 Request context and selected peer/session ID match; ACCEPT profile is checked
 * separately.
 * @retval -ETIMEDOUT Original request or reservation window has expired.
 * @retval -EBUSY OFFER is unavailable or ACCEPT defers the selected transfer.
 * @return Another negative argument or transcript mismatch error.
 * @warning Caller owns exclusive reservation and the expected transcript; this changes no state.
 */
int32_t lp0_codec_discovery_match(const struct lp0_codec_discovery *expected,
				  const struct lp0_codec_discovery *received, int64_t now_ms,
				  int64_t deadline_ms);

/**
 * @brief Open a session with event keys derived from the matched discovery transcript.
 * @param[in] selection Authenticated/local SELECT with a fresh tracker request nonce.
 * @param[in] acceptance Authenticated/local ACCEPT matching that SELECT.
 * @param[in] auth Cluster master key and authenticated tracker DevAddr; never modified.
 * @param[in] station True at the selected station, false at the tracker.
 * @param[in] now_ms Current nonnegative uptime before deadline_ms.
 * @param[in] deadline_ms Original exclusive event deadline, in uptime milliseconds.
 * @param[out] session Nonoverlapping owned output, cleared on failure.
 * @retval 0 Derived transport keys, replay credentials and TX/RX anchors are installed.
 * @return Negative transcript, argument, deadline or cryptographic error.
 * @warning Call only after authenticating and admitting both transcripts. A wrapping session ID
 * is safe only with a fresh request nonce. Device payload keys are not used by this function.
 */
int32_t lp0_codec_session_init(const struct lp0_codec_discovery *selection,
			       const struct lp0_codec_discovery *acceptance,
			       const struct lp0_link_key *auth, bool station, int64_t now_ms,
			       int64_t deadline_ms, struct lp0_codec_session *session);

/**
 * @brief Authenticate one custom event frame with the captured tracker address.
 * @param[in] session Live selected event from lp0_codec_session_init; never modified.
 * @param[in] kind DATA, SAVE_ACK, RECEIPT_REQUEST, LINK_PROBE/READY, or FINISH/FINISH_ACK.
 * @param[in] body Typed body; DATA includes window metadata; NULL only for empty LINK messages.
 * @param[in] length Body bytes; at most LP0_CODEC_FRAME_BODY_MAX.
 * @param[in] counter Fresh durably reserved local counter, greater than session->tx_counter.
 * @param[in] now_ms Current nonnegative monotonic uptime before session deadline.
 * @param[out] out Nonoverlapping complete custom frame, valid only on success.
 * @param[in] capacity Writable bytes, at most the actual radio's supported frame size.
 * @param[out] written Bytes written, zero on failure.
 * @retval 0 Frame encoded with the required direction and port; no TX or save occurred.
 * @return Negative argument, body, deadline, counter or framing error.
 * @warning Caller consumes/advances its TX anchor even after later TX failure. Counter wrap
 * requires fresh discovery with new event keys; it never stops logging or the durable allocator. No
 * counter is allocated.
 */
int32_t lp0_codec_frame_encode(const struct lp0_codec_session *session, enum lp0_codec_kind kind,
			       const uint8_t *body, size_t length, uint16_t counter, int64_t now_ms,
			       uint8_t *out, size_t capacity, size_t *written);

/**
 * @brief Authenticate an expected event frame and validate its complete protocol body.
 * @param[in] session Live selected event with last admitted peer counter; never modified.
 * @param[in] raw Complete custom frame, readable for length bytes.
 * @param[in] length Frame bytes, bounded by LORA_MAX_FRAME_SIZE.
 * @param[in] kind Exact expected protocol kind; no bitmask or command-window fallback.
 * @param[in] expected Required immutable window reference for SAVE_ACK, otherwise NULL.
 * @param[in] completion Expected COMPLETE/PARTIAL for FINISH_ACK; ignored for other kinds.
 * @param[in] now_ms Current nonnegative monotonic uptime before the original deadline.
 * @param[out] frame Owned authenticated body/result, cleared on rejection; DATA stays encrypted.
 * @retval 0 Peer, event, direction, port, fresh counter, body and receipt correlation validated.
 * @return Negative argument, version, deadline, counter, authentication or body error.
 * @warning Caller commits RX counter only after successful admission and never extends absolute
 * deadlines on rejected traffic. DATA application fields remain opaque. No flash flag is written.
 */
int32_t lp0_codec_frame_decode(const struct lp0_codec_session *session, const uint8_t *raw,
			       size_t length, enum lp0_codec_kind kind,
			       const struct lp0_codec_frame_ref *expected, uint8_t completion,
			       int64_t now_ms, struct lp0_codec_frame *frame);

#ifdef __cplusplus
}
#endif
#endif /* APP_LP0_CODEC_H_ */
/** @} */
