// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

package loom

// Loom's own shapes, which Loom delivers to a weave or which every protocol answers with, as Odin
// types. Loom defines them: each is declared here with Loom's name, and its shape is checked
// against the definition the C door holds when it is first made, so an Odin type that drifted
// from Loom's is refused rather than spoken. Their enumerators keep Loom's spelling, which is
// their wire name.

// Loom's notice that an ask this weave sent ended with no answer: told once, to the exact
// incarnation that asked. The shape alone is ordinary speech: check `ask_ended(mail)` first, and
// match `attempt` against the ticket the ask returned.
Ask_Ended :: struct {
	attempt: string, // the ask's queued attempt, as unsigned decimal
	target:  string, // the directed weave, decimal; empty for a role address
	role:    string, // the role as the ask addressed it
	shape:   string,
	version: i64,
	stage:   Ask_Ended_Stage,
}

// How far the ask got: an ask that ended `queued` reached no handler, so sending it again cannot
// repeat work.
Ask_Ended_Stage :: union {
	Ask_Not_Delivered,
	Ask_Not_Answered,
	Ask_Not_Kept,
	Answer_Not_Delivered,
}

Ask_Not_Delivered :: enum u8 {
	CapabilityDenied,
	NoSuchTarget,
	TargetUnavailable,
	NotAccepted,
	GateRefused,
	ApplicationFailed,
	AskerSealed,
}

Ask_Not_Answered :: enum u8 {
	Unanswered,
	HandlerFailed,
}

Ask_Not_Kept :: enum u8 {
	Released,
	RespondentReplaced,
	RespondentRemoved,
	RespondentDied,
	RespondentRetired,
}

Answer_Not_Delivered :: enum u8 {
	AnswerRefused,
}

// Loom's notice that an addressed send of this weave's was refused before any handler ran; check
// `dispatch_refused(mail)` first.
Dispatch_Refused :: struct {
	attempt: string,
	target:  string,
	role:    string,
	shape:   string,
	version: i64,
	reason:  string,
}

// The standard replies: "done", "no, and here is why", "here is what you asked for".
Ack :: struct {}
Refused :: struct {
	reason: string,
}
Result :: struct {
	value: string,
}

// The self-description door, answered by this package from the accept-set.
Describe_Accepted :: struct {}

@(init, private)
declare_standard_shapes :: proc "contextless" () {
	declare(Ask_Ended, "zen.AskEnded")
	declare(Ask_Ended_Stage, "zen.AskEnded.Stage", cases = {"queued", "delivered", "deferred", "answered"})
	declare(Ask_Not_Delivered, "zen.AskEnded.Queued")
	declare(Ask_Not_Answered, "zen.AskEnded.Delivered")
	declare(Ask_Not_Kept, "zen.AskEnded.Deferred")
	declare(Answer_Not_Delivered, "zen.AskEnded.Answered")
	declare(Dispatch_Refused, "zen.DispatchRefused")
	declare(Ack, "zen.Ack")
	declare(Refused, "zen.Refused")
	declare(Result, "zen.Result")
	declare(Describe_Accepted, "zen.DescribeAccepted")
}
