// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

package loom

// What a handler receives beside the message: the delivery's facts, which the host computed and
// no sender wrote, and the verbs it speaks with. Every message is built and serialized through
// the C door and handed to the host's door for it; the host stamps the sender, checks the grant
// and admits the bytes. A verb whose door this host does not have refuses, and is never sent
// another way instead.

import "core:c"
import "core:strings"

// A participant's identity on the bus. 0 is none.
Weave_Id :: distinct u64

Mail :: struct {
	host:              ^Host_Api,
	sender:            Weave_Id,
	reply_to:          Weave_Id,
	correlation:       u64,
	provenance:        Provenance,
	attested_sequence: i64,
	authored_role:     string,
	addressed_role:    string,
	turn_known:        bool,
	turn_at_ms:        i64,
	turn_date_at_ms:   i64,
}

// Why a send queued nothing, where the host said: the reasons that cross the seam.
Refusal_Reason :: enum u8 {
	None,
	Pending_Per_Sender,
	Role_Authorship_Denied,
	Ask_Ended_Not_Accepted,
}

// What a send came to: the queued attempt, or 0 and why nothing was queued. `status` is the host
// door's own answer. An answer's ticket carries 1 for "sent", since an answer has no attempt to
// name.
Ticket :: struct {
	attempt: u64,
	refusal: Refusal_Reason,
	status:  Zen_Status,
}

// Whether the send queued something.
ok :: proc "contextless" (t: Ticket) -> bool {
	return t.attempt != 0
}

@(private)
ticket_from :: proc "contextless" (status: Zen_Status, attempt: u64) -> Ticket {
	switch status {
	case ZEN_OK:
		return Ticket{attempt = attempt, status = status}
	case ZEN_ERR_PENDING_PER_SENDER:
		return Ticket{refusal = .Pending_Per_Sender, status = status}
	case ZEN_ERR_ROLE_AUTHORSHIP_DENIED:
		return Ticket{refusal = .Role_Authorship_Denied, status = status}
	case ZEN_ERR_ASK_ENDED_NOT_ACCEPTED:
		return Ticket{refusal = .Ask_Ended_Not_Accepted, status = status}
	}
	return Ticket{status = status}
}

@(private)
NO_DOOR :: Ticket{status = ZEN_ERR}

@(private)
mail_of :: proc(d: ^Delivery, host: ^Host_Api) -> Mail {
	m := Mail{host = host}
	if d == nil {
		return m
	}
	if delivery_has(d, offset_of(Delivery, correlation) + size_of(u64)) {
		m.sender = Weave_Id(d.sender)
		m.reply_to = Weave_Id(d.reply_to)
		m.correlation = d.correlation
	}
	if delivery_has(d, offset_of(Delivery, attested_sequence) + size_of(i64)) {
		switch d.provenance {
		case 1 ..= 4:
			m.provenance = Provenance(d.provenance)
		}
		m.attested_sequence = d.attested_sequence
	}
	if delivery_has(d, offset_of(Delivery, addressed_role) + size_of(cstring)) {
		m.authored_role = d.authored_role != nil ? strings.clone_from_cstring(d.authored_role, context.temp_allocator) : ""
		m.addressed_role = d.addressed_role != nil ? strings.clone_from_cstring(d.addressed_role, context.temp_allocator) : ""
	}
	if delivery_has(d, offset_of(Delivery, turn_date_ms) + size_of(i64)) && d.turn == ZEN_TURN_KNOWN {
		m.turn_known = true
		m.turn_at_ms = d.turn_ms
		m.turn_date_at_ms = d.turn_date_ms
	}
	return m
}

// ---- the delivery's facts ----------------------------------------------------------------------

// The turn's time: the host's steady clock when its wait began the turn this is delivered in, for
// durations and deadlines; not known in a turn no wait began, or to a weave its grant gives no
// time.
turn_ms :: proc "contextless" (mail: ^Mail) -> (ms: i64, known: bool) {
	return mail.turn_at_ms, mail.turn_known
}

// The calendar at that moment, milliseconds since 1970-01-01 UTC: for a person and a record, never
// a deadline. Known exactly when `turn_ms` is.
turn_date_ms :: proc "contextless" (mail: ^Mail) -> (ms: i64, known: bool) {
	return mail.turn_date_at_ms, mail.turn_known
}

// Whether this is the authorized answer to a request this weave sent: genuine, not necessarily the
// one awaited. Match the correlation against your own ask.
answers_ask :: proc "contextless" (mail: ^Mail) -> bool {
	return mail.provenance == .Answer
}

// Whether this is Loom's word that an ask this weave sent ended with no answer. Check it before
// trusting a zen.AskEnded: the shape alone is ordinary speech.
ask_ended :: proc "contextless" (mail: ^Mail) -> bool {
	return mail.provenance == .Ask_Ended
}

// Whether this is Loom's notice that an addressed send of this weave's was refused before any
// handler ran.
dispatch_refused :: proc "contextless" (mail: ^Mail) -> bool {
	return mail.provenance == .Dispatch_Refusal
}

// Whether Loom attests a lifecycle commit for this incarnation; `attested_sequence` is its
// sequence, to compare with the payload's own.
lifecycle_attested :: proc "contextless" (mail: ^Mail) -> bool {
	return mail.provenance == .Activation
}

// Whether this delivery was deliberately authored as `role`, verified when it was authored. Trust
// the role through this, the exact weave through `sender`.
authored_from_role :: proc "contextless" (mail: ^Mail, role: string) -> bool {
	return role != "" && mail.authored_role == role
}

// ---- speaking ------------------------------------------------------------------------------------

// The message as the bytes the door serializes it to, in the temp allocator; nil when `T` is no
// shape, or the value is not its shape.
@(private)
bytes_of :: proc(message: ^$T) -> ([]u8, bool) {
	shape, _ := shape_of(T)
	if shape == nil {
		return nil, false
	}
	v, st := encode(shape, message)
	if st != DOOR_OK {
		return nil, false
	}
	return serialized(v)
}

// Serialize `v`, which this takes, into the temp allocator.
@(private)
serialized :: proc(v: ^Door_Value) -> ([]u8, bool) {
	defer loom_value_free(v)
	out := Bytes_Out{data = make([dynamic]u8, context.temp_allocator)}
	if loom_serialize(v, sink_into(&out), NO_SINK) != DOOR_OK || out.lost {
		return nil, false
	}
	return out.data[:], true
}

@(private)
cstr :: proc(s: string) -> cstring {
	return strings.clone_to_cstring(s, context.temp_allocator)
}

// Reply to the delivery's reply address, or to its sender when it names none, echoing its
// correlation. Ordinary speech, checked against this weave's grant, and no answer: an answer is
// `answer`'s.
reply :: proc(mail: ^Mail, message: $T) -> Ticket {
	to := mail.reply_to != 0 ? mail.reply_to : mail.sender
	return send_to(mail, to, message, mail.correlation)
}

@(private)
send_to :: proc(mail: ^Mail, target: Weave_Id, message: $T, correlation: u64) -> Ticket {
	m := message
	bytes, ok := bytes_of(&m)
	if !ok || !host_has(mail.host, offset_of(Host_Api, send), rawptr(mail.host.send)) {
		return NO_DOOR
	}
	attempt: u64
	return ticket_from(mail.host.send(mail.host.ctx, u64(target), 0, correlation, raw_data(bytes), c.size_t(len(bytes)), &attempt), attempt)
}

@(private)
send_personal :: proc(mail: ^Mail, target: Weave_Id, message: $T, correlation: u64 = 0) -> Ticket {
	return send_to(mail, target, message, correlation)
}

// Publish to every weave that accepts the shape. How many heard it does not cross the seam.
publish_personal :: proc(mail: ^Mail, message: $T, correlation: u64 = 0) {
	m := message
	bytes, ok := bytes_of(&m)
	if ok && host_has(mail.host, offset_of(Host_Api, publish), rawptr(mail.host.publish)) {
		mail.host.publish(mail.host.ctx, 0, correlation, raw_data(bytes), c.size_t(len(bytes)))
	}
}

@(private)
send_to_role_personal :: proc(mail: ^Mail, role: string, message: $T, correlation: u64 = 0) -> Ticket {
	m := message
	bytes, ok := bytes_of(&m)
	if !ok || !host_has(mail.host, offset_of(Host_Api, send_to_role), rawptr(mail.host.send_to_role)) {
		return NO_DOOR
	}
	attempt: u64
	return ticket_from(mail.host.send_to_role(mail.host.ctx, cstr(role), 0, correlation, raw_data(bytes), c.size_t(len(bytes)), &attempt), attempt)
}

// Answer the message being handled, once, to its sender, with Loom's word that this is the answer.
// A second answer, or one to a root's delivery, is refused and never sent as speech instead.
answer :: proc(mail: ^Mail, message: $T) -> Ticket {
	m := message
	bytes, ok := bytes_of(&m)
	if !ok || !host_has(mail.host, offset_of(Host_Api, answer), rawptr(mail.host.answer)) {
		return NO_DOOR
	}
	st := mail.host.answer(mail.host.ctx, raw_data(bytes), c.size_t(len(bytes)))
	return st == ZEN_OK ? Ticket{attempt = 1, status = st} : Ticket{status = st}
}

// The answer right taken away with you (ANS-02), for a responder whose answer waits on messages not
// yet received: afterwards `answer` provides nothing here. Invalid (0) when this delivery had no
// answer right.
Deferred_Answer :: struct {
	token: u64,
}

defer_answer :: proc "contextless" (mail: ^Mail) -> Deferred_Answer {
	if !host_has(mail.host, offset_of(Host_Api, defer_answer), rawptr(mail.host.defer_answer)) {
		return {}
	}
	return Deferred_Answer{mail.host.defer_answer(mail.host.ctx)}
}

// Spend a deferred answer from a later delivery's handler: the host checks it is this incarnation's,
// and chooses the recipient and correlation.
answer_deferred :: proc(pending: Deferred_Answer, mail: ^Mail, message: $T) -> Ticket {
	if pending.token == 0 {
		return NO_DOOR
	}
	m := message
	bytes, ok := bytes_of(&m)
	if !ok || !host_has(mail.host, offset_of(Host_Api, answer_deferred), rawptr(mail.host.answer_deferred)) {
		return NO_DOOR
	}
	st := mail.host.answer_deferred(mail.host.ctx, pending.token, raw_data(bytes), c.size_t(len(bytes)))
	return st == ZEN_OK ? Ticket{attempt = 1, status = st} : Ticket{status = st}
}

// Abandon a deferred answer: the requester is not told, and the host's slot is reclaimed at once.
release_deferred :: proc "contextless" (pending: Deferred_Answer, mail: ^Mail) {
	if pending.token != 0 && host_has(mail.host, offset_of(Host_Api, release_deferred), rawptr(mail.host.release_deferred)) {
		mail.host.release_deferred(mail.host.ctx, pending.token)
	}
}

// ---- asks (ANS-08) ----------------------------------------------------------------------------------
// A send that waits on an answer and says so: Loom follows it to its answer or to one zen.AskEnded,
// told to this incarnation. The weave must accept `Ask_Ended`, or the ask is refused and queues
// nothing (`Ask_Ended_Not_Accepted`). Keep the ticket: the ending names its attempt.

@(private)
ask_through :: proc(mail: ^Mail, as_role: string, target: Weave_Id, to_role: string, message: $T, correlation: u64) -> Ticket {
	m := message
	bytes, ok := bytes_of(&m)
	if !ok || !host_has(mail.host, offset_of(Host_Api, ask), rawptr(mail.host.ask)) {
		return NO_DOOR
	}
	attempt: u64
	as_z: cstring = as_role != "" ? cstr(as_role) : nil
	to_z: cstring = to_role != "" ? cstr(to_role) : nil
	return ticket_from(mail.host.ask(mail.host.ctx, as_z, u64(target), to_z, 0, correlation, raw_data(bytes), c.size_t(len(bytes)), &attempt), attempt)
}

@(private)
ask_personal :: proc(mail: ^Mail, target: Weave_Id, message: $T, correlation: u64 = 0) -> Ticket {
	return ask_through(mail, "", target, "", message, correlation)
}

@(private)
ask_role_personal :: proc(mail: ^Mail, role: string, message: $T, correlation: u64 = 0) -> Ticket {
	return ask_through(mail, "", 0, role, message, correlation)
}

// ---- deliberate role authorship (MSG-07) ------------------------------------------------------------
// Holding a role is never speaking for it: a holder's ordinary send is personal speech. Speaking
// as the role is a deliberate act per statement, verified by the host when it is made:
//
//     loom.send(loom.as_role(mail, "matchmaker"), player, Match_Created{server = id})

// This weave speaking as `role`: a name, and no authority.
Role_Speech :: struct {
	mail: ^Mail,
	role: string,
}

as_role :: proc "contextless" (mail: ^Mail, role: string) -> Role_Speech {
	return Role_Speech{mail, role}
}

@(private)
send_as_role :: proc(speech: Role_Speech, target: Weave_Id, message: $T, correlation: u64 = 0) -> Ticket {
	mail := speech.mail
	m := message
	bytes, ok := bytes_of(&m)
	if !ok || !host_has(mail.host, offset_of(Host_Api, role_send), rawptr(mail.host.role_send)) {
		return NO_DOOR
	}
	attempt: u64
	return ticket_from(mail.host.role_send(mail.host.ctx, cstr(speech.role), u64(target), 0, correlation, raw_data(bytes), c.size_t(len(bytes)), &attempt), attempt)
}

@(private)
send_to_role_as_role :: proc(speech: Role_Speech, to_role: string, message: $T, correlation: u64 = 0) -> Ticket {
	mail := speech.mail
	m := message
	bytes, ok := bytes_of(&m)
	if !ok || !host_has(mail.host, offset_of(Host_Api, role_send_to_role), rawptr(mail.host.role_send_to_role)) {
		return NO_DOOR
	}
	attempt: u64
	return ticket_from(mail.host.role_send_to_role(mail.host.ctx, cstr(speech.role), cstr(to_role), 0, correlation, raw_data(bytes), c.size_t(len(bytes)), &attempt), attempt)
}

// What a role-authored publication came to: whether the role spoke, and to how many.
Role_Publication :: struct {
	authored:   bool,
	recipients: int,
	refusal:    Refusal_Reason,
	status:     Zen_Status,
}

@(private)
publish_as_role :: proc(speech: Role_Speech, message: $T, correlation: u64 = 0) -> Role_Publication {
	mail := speech.mail
	m := message
	bytes, ok := bytes_of(&m)
	if !ok || !host_has(mail.host, offset_of(Host_Api, role_publish), rawptr(mail.host.role_publish)) {
		return Role_Publication{status = ZEN_ERR}
	}
	recipients: u64
	st := mail.host.role_publish(mail.host.ctx, cstr(speech.role), 0, correlation, raw_data(bytes), c.size_t(len(bytes)), &recipients)
	switch st {
	case ZEN_OK:
		return Role_Publication{authored = true, recipients = int(recipients), status = st}
	case ZEN_ERR_PENDING_PER_SENDER:
		return Role_Publication{authored = true, recipients = int(recipients), refusal = .Pending_Per_Sender, status = st}
	case ZEN_ERR_ROLE_AUTHORSHIP_DENIED:
		return Role_Publication{refusal = .Role_Authorship_Denied, status = st}
	}
	return Role_Publication{status = st}
}

@(private)
ask_as_role :: proc(speech: Role_Speech, target: Weave_Id, message: $T, correlation: u64 = 0) -> Ticket {
	return ask_through(speech.mail, speech.role, target, "", message, correlation)
}

@(private)
ask_role_as_role :: proc(speech: Role_Speech, to_role: string, message: $T, correlation: u64 = 0) -> Ticket {
	return ask_through(speech.mail, speech.role, 0, to_role, message, correlation)
}

// Send to one weave, from `mail` as this weave or from `as_role(mail, role)` as the role.
send :: proc {
	send_personal,
	send_as_role,
}

// Send to whichever weave holds `role`, resolved at delivery. The grant must permit the shape to
// that role.
send_to_role :: proc {
	send_to_role_personal,
	send_to_role_as_role,
}

publish :: proc {
	publish_personal,
	publish_as_role,
}

ask :: proc {
	ask_personal,
	ask_as_role,
}

ask_role :: proc {
	ask_role_personal,
	ask_role_as_role,
}

// ---- calls (MSG-14) ----------------------------------------------------------------------------------

// Why a call has no answer, as Loom's CallRefusal names it.
Call_Refusal :: enum u8 {
	None,
	Not_Offered,
	Not_Authorized,
	No_Holder,
	Isolated,
	Linked,
	Not_Provided,
	Argument_Refused,
	Failed,
	Answer_Refused,
}

// Call the function the holder of `role` provides from `argument`'s shape to `Out`, run now,
// inside this handler: the answer, or the refusal and the words that came with it, is here before
// the next line. Nothing is delivered and no handler runs; the grant needs a call rule. The answer
// is admitted again here against this image's own `Out`.
call :: proc(mail: ^Mail, role: string, argument: $In, $Out: typeid) -> (answer: Out, refusal: Call_Refusal, words: string) {
	out_shape, _ := shape_of(Out)
	a := argument
	bytes, ok := bytes_of(&a)
	if out_shape == nil || !ok || !host_has(mail.host, offset_of(Host_Api, call), rawptr(mail.host.call)) {
		return {}, .Not_Offered, ""
	}
	answer_bytes := Bytes_Out{data = make([dynamic]u8, context.temp_allocator)}
	word_bytes := Bytes_Out{data = make([dynamic]u8, context.temp_allocator)}
	st := mail.host.call(mail.host.ctx, cstr(role), raw_data(bytes), c.size_t(len(bytes)), cstr(out_shape.name), out_shape.version, sink_into(&answer_bytes), sink_into(&word_bytes))
	words = string(word_bytes.data[:])
	if st != ZEN_OK {
		why := int(ZEN_ERR_CALL_BASE) - int(st)
		refusal = why > int(Call_Refusal.None) && why <= int(Call_Refusal.Answer_Refused) ? Call_Refusal(why) : .Failed
		return
	}
	if answer_bytes.lost {
		return {}, .Answer_Refused, "the answer was more than this library could hold"
	}
	gate_words := Bytes_Out{data = make([dynamic]u8, context.temp_allocator)}
	v, ast := admit_bytes(raw_data(answer_bytes.data), c.size_t(len(answer_bytes.data)), out_shape.schema, nil, &gate_words)
	if ast != DOOR_OK {
		return {}, .Answer_Refused, string(gate_words.data[:])
	}
	defer loom_value_free(v)
	if !decode(out_shape, v, &answer, context.temp_allocator) {
		return {}, .Answer_Refused, "the answer did not read as its shape"
	}
	return answer, .None, words
}
