/** @file lp0_codec.c
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_codec.c.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: Zephyr, tinycrypt and lorawan_tools includes replaced by
 * lp0_port.h; nothing else.
 * @brief Authenticated LP0 discovery and offload envelopes.
 */
#include "lp0_codec.h"

#include "lp0_port.h"

#include <errno.h>
#include <string.h>

/** Version prefix shared by authenticated discovery and selected-event payloads. */
static const uint8_t prv_magic[4] = {'L', 'P', '0', LP0_CODEC_VERSION};

/**
 * @brief Check whether a fixed identity contains at least one nonzero byte.
 * @param[in] bytes Non-NULL input readable for length bytes.
 * @param[in] length Input size.
 * @return True for a nonzero identity, false for an all-zero identity.
 */
static bool prv_nonzero(const uint8_t *bytes, size_t length)
{
	uint8_t value = 0U;
	for (size_t i = 0U; i < length; ++i) {
		value |= bytes[i];
	}
	return value != 0U;
}

/**
 * @brief Compare fixed authentication bytes without early mismatch return.
 * @param[in] left First readable input of length bytes.
 * @param[in] right Second readable input of length bytes.
 * @param[in] length Number of bytes to compare.
 * @return True only when all bytes match.
 */
static bool prv_equal(const uint8_t *left, const uint8_t *right, size_t length)
{
	uint8_t difference = 0U;
	for (size_t i = 0U; i < length; ++i) {
		difference |= left[i] ^ right[i];
	}
	return difference == 0U;
}

/**
 * @brief Identify protocol kinds emitted by the selected station.
 * @param[in] kind Supported discovery or event kind, already shape-checked by caller.
 * @return True for station messages, false for tracker messages.
 */
static bool prv_station_sender(enum lp0_codec_kind kind)
{
	return kind == LP0_CODEC_OFFER || kind == LP0_CODEC_ACCEPT || kind == LP0_CODEC_SAVE_ACK ||
	       kind == LP0_CODEC_LINK_READY || kind == LP0_CODEC_FINISH_ACK;
}

/**
 * @brief Determine the fixed discovery layout for a message kind.
 * @param[in] kind Candidate message kind.
 * @return Total body bytes including CMAC, or zero for a non-discovery kind.
 */
static size_t prv_discovery_size(enum lp0_codec_kind kind)
{
	if (kind == LP0_CODEC_DISCOVER) {
		return LP0_CODEC_DISCOVER_SIZE;
	}
	if (kind == LP0_CODEC_ACCEPT) {
		return LP0_CODEC_ACCEPT_SIZE;
	}
	return kind == LP0_CODEC_OFFER || kind == LP0_CODEC_SELECT ? LP0_CODEC_SELECTION_SIZE : 0U;
}

/**
 * @brief Require the supported LP0 protocol version.
 * @param[in] body Non-NULL input readable for length bytes.
 * @param[in] length Input length.
 * @retval 0 The supported LP0 magic and version are present.
 * @retval -EBADMSG Input is too short or not an LP0 envelope.
 * @retval -EPROTONOSUPPORT LP0 envelope has another version.
 */
static int32_t prv_version(const uint8_t *body, size_t length)
{
	if (length < 5U || memcmp(body, prv_magic, 3U) != 0) {
		return -EBADMSG;
	}
	return body[3] == LP0_CODEC_VERSION ? 0 : -EPROTONOSUPPORT;
}

/**
 * @brief Check supported capability bits and profile/transcript field bounds.
 * @param[in] message Non-NULL candidate discovery object.
 * @retval 0 All fields required by this kind are representable and supported.
 * @retval -EINVAL Invalid identity, kind, slot, readiness or profile.
 * @retval -ENOTSUP Required capabilities absent or unknown bits present.
 */
static int32_t prv_discovery_valid(const struct lp0_codec_discovery *message)
{
	if (prv_discovery_size(message->kind) == 0U ||
	    prv_nonzero(message->tracker_eui, sizeof(message->tracker_eui)) == false ||
	    prv_nonzero(message->request, sizeof(message->request)) == false ||
	    message->station_count == 0U || message->response_window_ms == 0U) {
		return -EINVAL;
	}
	if ((message->capabilities & LP0_CODEC_CAP_FRAME_ACK) == 0U ||
	    (message->capabilities & LP0_CODEC_CAP_WINDOW_ACK) == 0U ||
	    (message->capabilities & ~(LP0_CODEC_CAP_FRAME_ACK | LP0_CODEC_CAP_HANDOVER |
				       LP0_CODEC_CAP_WINDOW_ACK)) != 0U) {
		return -ENOTSUP;
	}
	if (message->kind == LP0_CODEC_DISCOVER) {
		return 0;
	}
	const struct lp0_codec_profile *profile = &message->profile;
	if (prv_nonzero(message->station_nonce, sizeof(message->station_nonce)) == false ||
	    prv_nonzero(message->station_eui, sizeof(message->station_eui)) == false ||
	    memcmp(message->station_eui, message->tracker_eui, sizeof(message->station_eui)) == 0 ||
	    message->slot >= message->station_count ||
	    (message->readiness != LP0_CODEC_READY && message->readiness != LP0_CODEC_BUSY) ||
	    (message->readiness == LP0_CODEC_BUSY && message->kind == LP0_CODEC_SELECT) ||
	    (message->session_id == 0U && message->readiness == LP0_CODEC_READY)) {
		return -EINVAL;
	}
	if (message->kind != LP0_CODEC_ACCEPT || message->readiness == LP0_CODEC_BUSY) {
		return profile->frequency_hz == 0U && profile->preamble_symbols == 0U &&
				       profile->bandwidth == 0U &&
				       profile->spreading_factor == 0U &&
				       profile->coding_rate == 0U && profile->power_dbm == 0 &&
				       profile->sync_word == 0U && message->switch_delay_ms == 0U
			       ? 0
			       : -EINVAL;
	}
	if (message->session_id == 0U || message->switch_delay_ms == 0U ||
	    message->switch_delay_ms > 60000U || profile->frequency_hz == 0U ||
	    profile->preamble_symbols == 0U || profile->bandwidth > 2U ||
	    profile->spreading_factor < 5U || profile->spreading_factor > 12U ||
	    profile->coding_rate < 1U || profile->coding_rate > 4U) {
		return -EINVAL;
	}
	return 0;
}

/**
 * @brief Serialize the eleven authenticated RF-profile bytes without structure padding.
 * @param[in] profile Validated profile.
 * @param[out] out Writable eleven-byte destination.
 */
static void prv_profile_write(const struct lp0_codec_profile *profile, uint8_t *out)
{
	sys_put_le32(profile->frequency_hz, out);
	out[4] = profile->bandwidth;
	out[5] = profile->spreading_factor;
	out[6] = profile->coding_rate;
	out[7] = (uint8_t)profile->power_dbm;
	sys_put_le16(profile->preamble_symbols, out + 8U);
	out[10] = profile->sync_word;
}

/**
 * @brief Decode the fixed profile fields for subsequent bounds checks.
 * @param[in] body Readable eleven-byte source.
 * @param[out] profile Destination whose fields are all assigned.
 */
static void prv_profile_read(const uint8_t *body, struct lp0_codec_profile *profile)
{
	profile->frequency_hz = sys_get_le32(body);
	profile->bandwidth = body[4];
	profile->spreading_factor = body[5];
	profile->coding_rate = body[6];
	profile->power_dbm = (int8_t)body[7];
	profile->preamble_symbols = sys_get_le16(body + 8U);
	profile->sync_word = body[10];
}

/**
 * @brief Serialize the request context retained by both peers for compact reply authentication.
 * @param message Non-NULL object with the live request identity and supported capability/count.
 * @param[out] out Writable 31-byte destination without structure padding.
 */
static void prv_request_write(const struct lp0_codec_discovery *message, uint8_t out[31])
{
	sys_put_le16(message->capabilities, out);
	out[2] = message->station_count;
	sys_put_le32(message->response_window_ms, out + 3U);
	memcpy(out + 7U, message->tracker_eui, 8U);
	memcpy(out + 15U, message->request, 16U);
}

/**
 * @brief Sign a discovery body, binding omitted reply fields to the original request context.
 * @param auth Common credentials with the authenticated tracker address.
 * @param message Validated message providing the original request context.
 * @param body Unsigned complete body, readable for length bytes.
 * @param length Body bytes before its sixteen-byte CMAC.
 * @param[out] tag Required writable sixteen-byte destination, valid only on success.
 * @retval 0 Domain, direction, address, body and omitted request fields were authenticated.
 * @retval -EIO A TinyCrypt operation failed.
 */
static int32_t prv_discovery_mac(const struct lp0_link_key *auth,
				 const struct lp0_codec_discovery *message, const uint8_t *body,
				 size_t length, uint8_t tag[16])
{
	const uint8_t derivation[] = {LP0_CODEC_VERSION};
	uint8_t key[16];
	int32_t err = lp0_crypto_derive(auth->key,
					prv_station_sender(message->kind) ? "LP0 discovery down"
									  : "LP0 discovery up",
					derivation, sizeof(derivation), key);
	if (err != 0) {
		return err;
	}
	uint8_t input[8U + LP0_CODEC_ACCEPT_SIZE + 31U];
	input[0] = LP0_CUSTOM_HEADER_SYNC_BYTES >> 8;
	input[1] = LP0_CUSTOM_HEADER_SYNC_BYTES & 0xFFU;
	for (size_t i = 0U; i < 4U; ++i) {
		input[2U + i] = auth->address[3U - i];
	}
	input[6] = LP0_CODEC_DISCOVERY_PORT;
	input[7] = length + 16U;
	memcpy(input + 8U, body, length);
	size_t total = 8U + length;
	if (message->kind != LP0_CODEC_DISCOVER) {
		prv_request_write(message, input + total);
		total += 31U;
	}
	return lp0_crypto_mac(key, input, total, tag);
}

int32_t lp0_codec_discovery_encode(const struct lp0_codec_discovery *message,
				   const struct lp0_link_key *auth, uint8_t *out, size_t capacity,
				   size_t *length)
{
	if (length == NULL) {
		return -EINVAL;
	}
	*length = 0U;
	if (message == NULL || auth == NULL || out == NULL) {
		return -EINVAL;
	}
	int32_t err = prv_discovery_valid(message);
	if (err != 0) {
		return err;
	}
	size_t required = prv_discovery_size(message->kind);
	if (capacity < required) {
		return -EMSGSIZE;
	}
	memcpy(out, prv_magic, sizeof(prv_magic));
	out[4] = (uint8_t)message->kind;
	sys_put_le16(message->counter, out + 5U);
	if (message->kind == LP0_CODEC_DISCOVER) {
		prv_request_write(message, out + 7U);
	} else {
		memcpy(out + 7U, message->station_eui, 8U);
		sys_put_le32(message->session_id, out + 15U);
		out[19] = message->slot;
		out[20] = (uint8_t)message->readiness;
		if (message->kind == LP0_CODEC_ACCEPT) {
			prv_profile_write(&message->profile, out + 21U);
			sys_put_le16(message->switch_delay_ms, out + 32U);
		}
		size_t nonce_offset = message->kind == LP0_CODEC_ACCEPT ? 34U : 21U;
		memcpy(out + nonce_offset, message->station_nonce, 16U);
	}
	err = prv_discovery_mac(auth, message, out, required - 16U, out + required - 16U);
	if (err == 0) {
		*length = required;
	}
	return err;
}

int32_t lp0_codec_discovery_decode(const uint8_t *body, size_t length,
				   const struct lp0_link_key *auth,
				   const struct lp0_codec_discovery *request,
				   struct lp0_codec_discovery *message)
{
	if (message == NULL) {
		return -EINVAL;
	}
	memset(message, 0, sizeof(*message));
	if (body == NULL || auth == NULL) {
		return -EINVAL;
	}
	int32_t err = prv_version(body, length);
	if (err != 0) {
		return err;
	}
	enum lp0_codec_kind kind = (enum lp0_codec_kind)body[4];
	if (prv_discovery_size(kind) == 0U || length != prv_discovery_size(kind)) {
		return -EBADMSG;
	}
	struct lp0_codec_discovery candidate = {.kind = kind, .counter = sys_get_le16(body + 5U)};
	if (kind == LP0_CODEC_DISCOVER) {
		candidate.capabilities = sys_get_le16(body + 7U);
		candidate.station_count = body[9];
		candidate.response_window_ms = sys_get_le32(body + 10U);
		memcpy(candidate.tracker_eui, body + 14U, 8U);
		memcpy(candidate.request, body + 22U, 16U);
	} else {
		if (request == NULL || prv_discovery_valid(request) != 0) {
			return -EINVAL;
		}
		candidate.capabilities = request->capabilities;
		candidate.station_count = request->station_count;
		candidate.response_window_ms = request->response_window_ms;
		memcpy(candidate.tracker_eui, request->tracker_eui, 8U);
		memcpy(candidate.request, request->request, 16U);
		memcpy(candidate.station_eui, body + 7U, 8U);
		candidate.session_id = sys_get_le32(body + 15U);
		candidate.slot = body[19];
		candidate.readiness = (enum lp0_codec_readiness)body[20];
		if (kind == LP0_CODEC_ACCEPT) {
			prv_profile_read(body + 21U, &candidate.profile);
			candidate.switch_delay_ms = sys_get_le16(body + 32U);
		}
		size_t nonce_offset = kind == LP0_CODEC_ACCEPT ? 34U : 21U;
		memcpy(candidate.station_nonce, body + nonce_offset, 16U);
	}
	uint8_t tag[16];
	err = prv_discovery_mac(auth, &candidate, body, length - sizeof(tag), tag);
	if (err != 0) {
		return err;
	}
	if (prv_equal(tag, body + length - sizeof(tag), sizeof(tag)) == false) {
		return -EACCES;
	}
	err = prv_discovery_valid(&candidate);
	if (err == 0) {
		*message = candidate;
	}
	return err;
}

/**
 * @brief Sign a STATUS body with its own derived key, header address, port and length.
 * @param auth Cluster master key with the sender address.
 * @param body Unsigned body, readable for length bytes.
 * @param length Body bytes before its sixteen-byte CMAC, at most LP0_CODEC_FRAME_BODY_MAX - 16.
 * @param[out] tag Required writable sixteen-byte destination, valid only on success.
 * @retval 0 The body was authenticated.
 * @retval -EIO A TinyCrypt operation failed.
 */
static int32_t prv_status_mac(const struct lp0_link_key *auth, const uint8_t *body, size_t length,
			      uint8_t tag[16])
{
	const uint8_t derivation[] = {LP0_CODEC_VERSION};
	uint8_t key[16];
	int32_t err =
		lp0_crypto_derive(auth->key, "LP0 status", derivation, sizeof(derivation), key);
	if (err != 0) {
		return err;
	}
	uint8_t input[8U + LP0_CODEC_FRAME_BODY_MAX];
	input[0] = LP0_CUSTOM_HEADER_SYNC_BYTES >> 8;
	input[1] = LP0_CUSTOM_HEADER_SYNC_BYTES & 0xFFU;
	for (size_t i = 0U; i < 4U; ++i) {
		input[2U + i] = auth->address[3U - i];
	}
	input[6] = LP0_CODEC_DISCOVERY_PORT;
	input[7] = length + 16U;
	memcpy(input + 8U, body, length);
	return lp0_crypto_mac(key, input, 8U + length, tag);
}

int32_t lp0_codec_status_encode(const struct lp0_codec_status *status,
				const struct lp0_link_key *auth, uint8_t *out, size_t capacity,
				size_t *length)
{
	if (length == NULL) {
		return -EINVAL;
	}
	*length = 0U;
	if (status == NULL || auth == NULL || out == NULL || status->inner == NULL ||
	    status->inner_length < LORAWAN_FRAME_OVERHEAD ||
	    status->inner_length > LP0_CODEC_STATUS_INNER_MAX ||
	    prv_nonzero(status->station_eui, sizeof(status->station_eui)) == false) {
		return -EINVAL;
	}
	size_t required = LP0_CODEC_STATUS_OVERHEAD + status->inner_length;
	if (capacity < required) {
		return -EMSGSIZE;
	}
	memcpy(out, prv_magic, sizeof(prv_magic));
	out[4] = LP0_CODEC_STATUS;
	sys_put_le16(status->counter, out + 5U);
	memcpy(out + 7U, status->station_eui, 8U);
	out[15] = (uint8_t)status->inner_length;
	memmove(out + 16U, status->inner, status->inner_length);
	int32_t err = prv_status_mac(auth, out, required - 16U, out + required - 16U);
	if (err == 0) {
		*length = required;
	}
	return err;
}

int32_t lp0_codec_status_decode(const uint8_t *body, size_t length, const struct lp0_link_key *auth,
				struct lp0_codec_status *status)
{
	if (status == NULL) {
		return -EINVAL;
	}
	memset(status, 0, sizeof(*status));
	if (body == NULL || auth == NULL) {
		return -EINVAL;
	}
	int32_t err = prv_version(body, length);
	if (err != 0) {
		return err;
	}
	if (body[4] != LP0_CODEC_STATUS || length < LP0_CODEC_STATUS_OVERHEAD ||
	    length > LP0_CODEC_FRAME_BODY_MAX || length != LP0_CODEC_STATUS_OVERHEAD + body[15] ||
	    body[15] < LORAWAN_FRAME_OVERHEAD || prv_nonzero(body + 7U, 8U) == false) {
		return -EBADMSG;
	}
	uint8_t tag[16];
	err = prv_status_mac(auth, body, length - sizeof(tag), tag);
	if (err != 0) {
		return err;
	}
	if (prv_equal(tag, body + length - sizeof(tag), sizeof(tag)) == false) {
		return -EACCES;
	}
	status->counter = sys_get_le16(body + 5U);
	memcpy(status->station_eui, body + 7U, 8U);
	status->inner = body + 16U;
	status->inner_length = body[15];
	return 0;
}

int32_t lp0_codec_discovery_match(const struct lp0_codec_discovery *expected,
				  const struct lp0_codec_discovery *received, int64_t now_ms,
				  int64_t deadline_ms)
{
	if (expected == NULL || received == NULL || now_ms < 0 ||
	    prv_discovery_valid(expected) != 0 || prv_discovery_valid(received) != 0) {
		return -EINVAL;
	}
	if (now_ms >= deadline_ms) {
		return -ETIMEDOUT;
	}
	if (!((expected->kind == LP0_CODEC_DISCOVER && received->kind == LP0_CODEC_OFFER) ||
	      (expected->kind == LP0_CODEC_OFFER && received->kind == LP0_CODEC_SELECT) ||
	      (expected->kind == LP0_CODEC_SELECT && received->kind == LP0_CODEC_ACCEPT)) ||
	    expected->station_count != received->station_count ||
	    expected->response_window_ms != received->response_window_ms ||
	    expected->capabilities != received->capabilities ||
	    memcmp(expected->tracker_eui, received->tracker_eui, 8U) != 0 ||
	    prv_equal(expected->request, received->request, 16U) == false) {
		return -EBADMSG;
	}
	if (expected->kind != LP0_CODEC_DISCOVER &&
	    (prv_equal(expected->station_nonce, received->station_nonce, 16U) == false ||
	     expected->slot != received->slot || expected->session_id != received->session_id ||
	     memcmp(expected->station_eui, received->station_eui, 8U) != 0)) {
		return -EBADMSG;
	}
	return received->readiness == LP0_CODEC_BUSY || (expected->kind != LP0_CODEC_DISCOVER &&
							 expected->readiness == LP0_CODEC_BUSY)
		       ? -EBUSY
		       : 0;
}

int32_t lp0_codec_session_init(const struct lp0_codec_discovery *selection,
			       const struct lp0_codec_discovery *acceptance,
			       const struct lp0_link_key *auth, bool station, int64_t now_ms,
			       int64_t deadline_ms, struct lp0_codec_session *session)
{
	if (session == NULL) {
		return -EINVAL;
	}
	memset(session, 0, sizeof(*session));
	if (selection == NULL || acceptance == NULL || auth == NULL ||
	    selection->kind != LP0_CODEC_SELECT || acceptance->kind != LP0_CODEC_ACCEPT) {
		return -EINVAL;
	}
	int32_t err = lp0_codec_discovery_match(selection, acceptance, now_ms, deadline_ms);
	if (err != 0) {
		return err;
	}

	uint8_t context[78];
	context[0] = LP0_CODEC_VERSION;
	memcpy(context + 1U, auth->address, 4U);
	prv_request_write(selection, context + 5U);
	memcpy(context + 36U, acceptance->station_eui, 8U);
	memcpy(context + 44U, acceptance->station_nonce, 16U);
	sys_put_le32(acceptance->session_id, context + 60U);
	context[64] = acceptance->slot;
	prv_profile_write(&acceptance->profile, context + 65U);
	sys_put_le16(acceptance->switch_delay_ms, context + 76U);
	struct lp0_codec_session candidate = {
		.session_id = selection->session_id,
		.station = station,
		.tx_counter = station ? acceptance->counter : selection->counter,
		.rx_counter = station ? selection->counter : acceptance->counter,
		.deadline_ms = deadline_ms,
	};
	memcpy(candidate.address, auth->address, sizeof(candidate.address));
	err = lp0_crypto_derive(auth->key, "LP0 session up", context, sizeof(context),
				candidate.uplink);
	if (err == 0) {
		err = lp0_crypto_derive(auth->key, "LP0 session down", context, sizeof(context),
					candidate.downlink);
	}
	if (err == 0) {
		*session = candidate;
	}
	return err;
}

/**
 * @brief Check the immutable identity and supported window length.
 * @param id Candidate nonzero window identity.
 * @param length Candidate number of DATA slots.
 * @return True when both fields are supported.
 */
static bool prv_window_valid(uint16_t id, uint8_t length)
{
	return id != 0U && length > 0U && length <= LP0_CODEC_WINDOW_MAX;
}

int32_t lp0_codec_reassemble(struct lp0_codec_reassembly *assembly,
			     const struct lp0_codec_frame *frame, uint8_t out[LP0_CODEC_INNER_MAX],
			     size_t *length)
{
	if (length == NULL) {
		return -EINVAL;
	}
	*length = 0U;
	if (assembly == NULL || frame == NULL || out == NULL || frame->kind != LP0_CODEC_DATA ||
	    frame->inner_length < LORAWAN_FRAME_OVERHEAD ||
	    frame->inner_length > LP0_CODEC_INNER_MAX || frame->fragment >= frame->fragments ||
	    frame->fragments != (frame->inner_length > LP0_CODEC_FRAGMENT_MAX ? 2U : 1U) ||
	    prv_window_valid(frame->window.id, frame->window.length) == false ||
	    frame->window.slot >= frame->window.length) {
		return -EINVAL;
	}
	size_t offset = frame->fragment * LP0_CODEC_FRAGMENT_MAX;
	size_t expected = MIN(frame->inner_length - offset, LP0_CODEC_FRAGMENT_MAX);
	if (frame->length != expected) {
		return -EBADMSG;
	}
	if (frame->fragment == 0U) {
		assembly->pending = false;
		assembly->window = frame->window.id;
		assembly->slot = frame->window.slot;
		assembly->length = frame->inner_length;
	} else if (assembly->pending == false || assembly->window != frame->window.id ||
		   assembly->slot != frame->window.slot ||
		   assembly->length != frame->inner_length) {
		return -ESTALE;
	}
	memcpy(assembly->bytes + offset, frame->body, frame->length);
	assembly->pending = frame->fragment + 1U < frame->fragments;
	if (assembly->pending == true) {
		return -EAGAIN;
	}
	memcpy(out, assembly->bytes, assembly->length);
	*length = assembly->length;
	return 0;
}

int32_t lp0_codec_data_identity(const struct lp0_codec_session *session, const uint8_t *records,
				size_t length, uint8_t identity[16])
{
	if (identity == NULL) {
		return -EINVAL;
	}
	memset(identity, 0, 16U);
	if (session == NULL || session->session_id == 0U || records == NULL) {
		return -EINVAL;
	}
	if (length == 0U || length > LP0_CODEC_DESCRIPTOR_SIZE + LP0_CODEC_INNER_MAX) {
		return -EMSGSIZE;
	}
	uint8_t domain[9] = {'L', 'P', '0', LP0_CODEC_VERSION, 'I', 0U, 0U, 0U, 0U};
	sys_put_le32(session->session_id, domain + 5U);
	uint8_t result[16];
	const struct lp0_port_part parts[] = {{domain, sizeof(domain)}, {records, length}};
	if (lp0_port_cmac(session->uplink, parts, 2U, result) != 0) {
		return -EIO;
	}
	memcpy(identity, result, sizeof(result));
	return 0;
}

int32_t lp0_codec_window_data_encode(const struct lp0_codec_window *window, const uint8_t *records,
				     size_t records_length, uint8_t *out, size_t capacity,
				     size_t *length)
{
	if (length == NULL) {
		return -EINVAL;
	}
	*length = 0U;
	if (window == NULL || out == NULL || records == NULL ||
	    prv_window_valid(window->id, window->length) == false ||
	    window->slot >= window->length) {
		return -EINVAL;
	}
	if (records_length > LP0_CODEC_FRAME_BODY_MAX - LP0_CODEC_WINDOW_HEADER_SIZE ||
	    capacity < records_length + LP0_CODEC_WINDOW_HEADER_SIZE) {
		return -EMSGSIZE;
	}
	memmove(out + LP0_CODEC_WINDOW_HEADER_SIZE, records, records_length);
	sys_put_le16(window->id, out);
	out[2] = window->slot;
	out[3] = window->length;
	out[4] = window->ack_req == true ? 1U : 0U;
	*length = records_length + LP0_CODEC_WINDOW_HEADER_SIZE;
	return 0;
}

int32_t lp0_codec_window_data_view(const uint8_t *body, size_t length,
				   struct lp0_codec_window *window, const uint8_t **records,
				   size_t *records_length)
{
	if (window == NULL || records == NULL || records_length == NULL) {
		return -EINVAL;
	}
	memset(window, 0, sizeof(*window));
	*records = NULL;
	*records_length = 0U;
	if (body == NULL || length <= LP0_CODEC_WINDOW_HEADER_SIZE || length > LP0_CODEC_BODY_MAX ||
	    prv_window_valid(sys_get_le16(body), body[3]) == false || body[2] >= body[3] ||
	    body[4] > 1U) {
		return -EBADMSG;
	}
	if (length < 9U || length > LP0_CODEC_FRAME_BODY_MAX) {
		return -EBADMSG;
	}
	uint8_t fragment = body[5];
	uint8_t fragments = body[6];
	uint8_t inner_length = body[7];
	uint8_t expected = inner_length > LP0_CODEC_FRAGMENT_MAX ? 2U : 1U;
	if (inner_length < LORAWAN_FRAME_OVERHEAD || inner_length > LP0_CODEC_INNER_MAX ||
	    fragments != expected || fragment >= fragments) {
		return -EBADMSG;
	}
	size_t fragment_length = fragment == 0U ? MIN(inner_length, LP0_CODEC_FRAGMENT_MAX)
						: inner_length - LP0_CODEC_FRAGMENT_MAX;
	if (length != 8U + fragment_length || (body[4] != 0U && fragment + 1U != fragments)) {
		return -EBADMSG;
	}
	*window = (struct lp0_codec_window){.id = sys_get_le16(body),
					    .slot = body[2],
					    .length = body[3],
					    .ack_req = body[4] != 0U};
	*records = body + LP0_CODEC_WINDOW_HEADER_SIZE;
	*records_length = length - LP0_CODEC_WINDOW_HEADER_SIZE;
	return 0;
}

int32_t lp0_codec_window_ack_encode(uint16_t window_id, uint8_t window_length, uint8_t saved_slots,
				    bool stop, uint8_t *out, size_t capacity, size_t *length)
{
	if (length == NULL) {
		return -EINVAL;
	}
	*length = 0U;
	if (out == NULL || prv_window_valid(window_id, window_length) == false ||
	    (saved_slots >> window_length) != 0U) {
		return -EINVAL;
	}
	if (capacity < LP0_CODEC_WINDOW_ACK_SIZE) {
		return -EMSGSIZE;
	}
	sys_put_le16(window_id, out);
	out[2] = window_length;
	out[3] = saved_slots;
	out[4] = stop == true ? 1U : 0U;
	*length = LP0_CODEC_WINDOW_ACK_SIZE;
	return 0;
}

int32_t lp0_codec_window_ack_decode(const uint8_t *body, size_t length,
				    const struct lp0_codec_frame_ref *expected,
				    struct lp0_codec_receipt *receipt)
{
	if (receipt == NULL) {
		return -EINVAL;
	}
	memset(receipt, 0, sizeof(*receipt));
	if (body == NULL || expected == NULL ||
	    prv_window_valid(expected->window_id, expected->window_length) == false) {
		return -EINVAL;
	}
	if (length != LP0_CODEC_WINDOW_ACK_SIZE || sys_get_le16(body) != expected->window_id ||
	    body[2] != expected->window_length || (body[3] >> body[2]) != 0U || body[4] > 1U) {
		return -EBADMSG;
	}
	receipt->window_id = expected->window_id;
	receipt->window_length = expected->window_length;
	receipt->saved_slots = body[3];
	receipt->saved = body[3] == (uint8_t)((1U << body[2]) - 1U);
	receipt->stop = body[4] != 0U;
	return 0;
}

int32_t lp0_codec_receipt_request_encode(uint16_t window_id, uint8_t window_length, uint8_t *out,
					 size_t capacity, size_t *length)
{
	if (length == NULL) {
		return -EINVAL;
	}
	*length = 0U;
	if (out == NULL || prv_window_valid(window_id, window_length) == false) {
		return -EINVAL;
	}
	if (capacity < LP0_CODEC_RECEIPT_REQUEST_SIZE) {
		return -EMSGSIZE;
	}
	sys_put_le16(window_id, out);
	out[2] = window_length;
	*length = LP0_CODEC_RECEIPT_REQUEST_SIZE;
	return 0;
}

/**
 * @brief Validate a selected event and its unchanged absolute receive/progress deadline.
 * @param[in] session Captured caller-owned context, or NULL.
 * @param[in] now_ms Current monotonic uptime.
 * @retval 0 Event fields and live window are usable.
 * @retval -EINVAL Invalid context, session ID or uptime.
 * @retval -ETIMEDOUT Event admission has expired.
 */
static int32_t prv_session_valid(const struct lp0_codec_session *session, int64_t now_ms)
{
	if (session == NULL || now_ms < 0 || session->session_id == 0U) {
		return -EINVAL;
	}
	return now_ms < session->deadline_ms ? 0 : -ETIMEDOUT;
}

/**
 * @brief Require a fresh bounded counter without reusing its value in the same session.
 * @param[in] last Last consumed/admitted counter from the same sender.
 * @param[in] candidate Current candidate counter.
 * @retval 0 Counter advances by one through 4097 values.
 * @retval -ERANGE Counter repeats, wraps or skips beyond the supported window.
 * @warning A wrap requires a fresh session; durable allocation itself keeps wrapping normally.
 */
static int32_t prv_counter_valid(uint16_t last, uint16_t candidate)
{
	return candidate > last && (uint32_t)candidate - last <= 4097U ? 0 : -ERANGE;
}

/**
 * @brief Validate an event body without interpreting DATA application records.
 * @param[in] kind Exact supported event kind.
 * @param[in] body Candidate bytes; NULL only for a zero-length LINK body.
 * @param[in] length Body size.
 * @retval 0 Body is structurally valid; receipt correlation remains a separate check.
 * @return Negative unsupported-kind, length or field error.
 */
static int32_t prv_body_valid(enum lp0_codec_kind kind, const uint8_t *body, size_t length)
{
	if ((body == NULL && length != 0U) || length > LP0_CODEC_BODY_MAX) {
		return -EINVAL;
	}
	switch (kind) {
	case LP0_CODEC_DATA: {
		struct lp0_codec_window window;
		const uint8_t *records;
		size_t records_length;
		return lp0_codec_window_data_view(body, length, &window, &records, &records_length);
	}
	case LP0_CODEC_SAVE_ACK:
		return body != NULL && length == LP0_CODEC_WINDOW_ACK_SIZE &&
				       prv_window_valid(sys_get_le16(body), body[2]) == true &&
				       (body[3] >> body[2]) == 0U && body[4] <= 1U
			       ? 0
			       : -EBADMSG;
	case LP0_CODEC_RECEIPT_REQUEST:
		return body != NULL && length == LP0_CODEC_RECEIPT_REQUEST_SIZE &&
				       prv_window_valid(sys_get_le16(body), body[2]) == true
			       ? 0
			       : -EBADMSG;
	case LP0_CODEC_LINK_PROBE:
	case LP0_CODEC_LINK_READY:
		return length == 0U ? 0 : -EBADMSG;
	case LP0_CODEC_FINISH:
	case LP0_CODEC_FINISH_ACK:
		return length == 1U && body[0] <= LP0_CODEC_PARTIAL ? 0 : -EBADMSG;
	default:
		return -EPROTONOSUPPORT;
	}
}

int32_t lp0_codec_frame_encode(const struct lp0_codec_session *session, enum lp0_codec_kind kind,
			       const uint8_t *body, size_t length, uint16_t counter, int64_t now_ms,
			       uint8_t *out, size_t capacity, size_t *written)
{
	if (written == NULL) {
		return -EINVAL;
	}
	*written = 0U;
	if (out == NULL) {
		return -EINVAL;
	}
	int32_t err = prv_session_valid(session, now_ms);
	if (err != 0) {
		return err;
	}
	err = prv_body_valid(kind, body, length);
	if (err != 0) {
		return err;
	}
	if (prv_station_sender(kind) != session->station) {
		return -EACCES;
	}
	err = prv_counter_valid(session->tx_counter, counter);
	if (err != 0) {
		return err;
	}
	size_t total = 8U + LP0_CODEC_TRANSPORT_HEADER_SIZE + length + 16U;
	if (length > LP0_CODEC_FRAME_BODY_MAX || total > capacity || total > LORA_MAX_FRAME_SIZE) {
		return -EMSGSIZE;
	}
	out[0] = LP0_CUSTOM_HEADER_SYNC_BYTES >> 8;
	out[1] = LP0_CUSTOM_HEADER_SYNC_BYTES & 0xFFU;
	for (size_t i = 0U; i < 4U; ++i) {
		out[2U + i] = session->address[3U - i];
	}
	out[6] = kind == LP0_CODEC_DATA ? LP0_CODEC_DATA_PORT : LP0_CODEC_CONTROL_PORT;
	out[7] = total - 8U;
	memcpy(out + 8U, prv_magic, sizeof(prv_magic));
	out[12] = (uint8_t)kind;
	sys_put_le32(session->session_id, out + 13U);
	sys_put_le16(counter, out + 17U);
	if (length != 0U) {
		memcpy(out + 19U, body, length);
	}
	err = lp0_crypto_mac(session->station ? session->downlink : session->uplink, out,
			     total - 16U, out + total - 16U);
	if (err == 0) {
		*written = total;
	}
	return err;
}

int32_t lp0_codec_frame_decode(const struct lp0_codec_session *session, const uint8_t *raw,
			       size_t length, enum lp0_codec_kind kind,
			       const struct lp0_codec_frame_ref *expected, uint8_t completion,
			       int64_t now_ms, struct lp0_codec_frame *frame)
{
	if (frame == NULL) {
		return -EINVAL;
	}
	memset(frame, 0, sizeof(*frame));
	if (raw == NULL || length < 35U || length > LORA_MAX_FRAME_SIZE ||
	    (kind == LP0_CODEC_SAVE_ACK && expected == NULL) ||
	    (kind != LP0_CODEC_SAVE_ACK && expected != NULL)) {
		return -EINVAL;
	}
	int32_t err = prv_session_valid(session, now_ms);
	if (err != 0) {
		return err;
	}
	if (prv_station_sender(kind) == session->station) {
		return -EACCES;
	}
	uint8_t port = kind == LP0_CODEC_DATA ? LP0_CODEC_DATA_PORT : LP0_CODEC_CONTROL_PORT;
	if (raw[0] != (LP0_CUSTOM_HEADER_SYNC_BYTES >> 8) ||
	    raw[1] != (LP0_CUSTOM_HEADER_SYNC_BYTES & 0xFFU) || raw[6] != port ||
	    raw[7] != length - 8U || prv_version(raw + 8U, length - 8U) != 0 || raw[12] != kind ||
	    sys_get_le32(raw + 13U) != session->session_id) {
		return -EBADMSG;
	}
	for (size_t i = 0U; i < 4U; ++i) {
		if (raw[2U + i] != session->address[3U - i]) {
			return -EACCES;
		}
	}
	uint8_t tag[16];
	err = lp0_crypto_mac(session->station ? session->uplink : session->downlink, raw,
			     length - 16U, tag);
	if (err != 0) {
		return err;
	}
	if (lp0_crypto_equal(tag, raw + length - 16U, sizeof(tag)) == false) {
		return -EACCES;
	}
	uint16_t counter = sys_get_le16(raw + 17U);
	err = prv_counter_valid(session->rx_counter, counter);
	if (err != 0) {
		return err;
	}
	const uint8_t *body = raw + 19U;
	size_t body_length = length - 35U;
	err = prv_body_valid(kind, body, body_length);
	if (err != 0) {
		return err;
	}
	struct lp0_codec_receipt receipt = {0};
	if (kind == LP0_CODEC_SAVE_ACK) {
		err = lp0_codec_window_ack_decode(body, body_length, expected, &receipt);
		if (err != 0) {
			return err;
		}
	}
	if (kind == LP0_CODEC_FINISH_ACK && body[0] != completion) {
		return -EBADMSG;
	}
	if (kind == LP0_CODEC_DATA) {
		const uint8_t *records;
		size_t records_length;
		err = lp0_codec_window_data_view(body, body_length, &frame->window, &records,
						 &records_length);
		if (err != 0) {
			return err;
		}
		frame->fragment = records[0];
		frame->fragments = records[1];
		frame->inner_length = records[2];
		body = records + 3U;
		body_length = records_length - 3U;
	} else if (kind == LP0_CODEC_RECEIPT_REQUEST) {
		frame->window.id = sys_get_le16(body);
		frame->window.length = body[2];
	}
	frame->kind = kind;
	frame->counter = counter;
	frame->length = body_length;
	frame->receipt = receipt;
	if (body_length > 0U) {
		memcpy(frame->body, body, body_length);
	}
	return 0;
}
