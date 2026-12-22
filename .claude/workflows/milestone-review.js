export const meta = {
  name: 'milestone-review',
  description: 'Three reviewers check a milestone diff; a fourth tries to disprove each finding',
  whenToUse: 'End of each milestone. args: {milestone: "M1", range: "<base>..<head>", notes: "optional"}',
  phases: [{ title: 'Review' }, { title: 'Disprove' }],
}
if (!args || !args.milestone || !/^[\w./-]+\.\.[\w./-]+$/.test(args.range || '')) throw new Error('args: {milestone, range: "base..head"}')
const { milestone, range, notes } = args
const FINDING = { type: 'object', required: ['title', 'file', 'line', 'severity', 'scenario', 'fix'], properties: {
  title: { type: 'string' }, file: { type: 'string' }, line: { type: 'integer' },
  severity: { enum: ['critical', 'important', 'minor'] },
  scenario: { type: 'string', description: 'Concrete input or state, and the wrong result' }, fix: { type: 'string' } } }
const REPORT = { type: 'object', required: ['findings', 'checked', 'notChecked'], properties: {
  findings: { type: 'array', maxItems: 12, items: FINDING }, checked: { type: 'string' }, notChecked: { type: 'string' } } }
const RULES = `Review milestone ${milestone} of this repository: \`git diff ${range}\`. Its scope and exit criteria are in docs/PLAN.md, details in docs/plans/ if a file for it exists, and the design in docs/SPEC.md. Each task was already reviewed alone, so look for what that misses: problems between tasks, and anything the milestone promised but does not do.
Read-only: do not change the working tree, index or branch, do not push, and do not spawn agents. Put experiments and build folders in a temporary folder outside the repository, and remove nothing you did not create. Report only problems you can tie to a line and a concrete scenario; reproduce them where that is cheap. No style opinions. Most serious first.${notes ? `\nContext: ${notes}` : ''}`
const FOCUS = [
  ['correctness', 'Focus: correctness. Wrong results, crashes, undefined behaviour, data loss, unhandled errors, and platform differences between macOS, Windows and Linux.'],
  ['architecture', 'Focus: architecture and performance. The seven requirements and dependency rules in CLAUDE.md, interfaces that differ from the spec, ownership and threading, needless complexity, and work that grows faster than the document.'],
  ['tests', 'Focus: tests against the spec. For each exit criterion and each promised behaviour, find the test that would fail if it broke. Look for tests that cannot fail, missing edge cases the spec names, and claims in docs or README that nothing verifies.'],
]
phase('Review')
const done = (await parallel(FOCUS.map(([key, text]) => () =>
  agent(`${RULES}\n${text}`, { label: `review:${key}`, phase: 'Review', agentType: 'reviewer', schema: REPORT }).then(r => r && { key, ...r })))).filter(Boolean)
const missing = FOCUS.map(f => f[0]).filter(k => !done.some(r => r.key === k))
if (missing.length) log(`No result from: ${missing.join(', ')}`)
const all = done.flatMap(r => r.findings.map(f => ({ by: r.key, ...f }))).map((f, id) => ({ id, ...f }))
const coverage = done.map(({ key, checked, notChecked }) => ({ key, checked, notChecked }))
if (!all.length) return { milestone, range, missing, coverage, confirmed: [], rejected: [], unverified: [] }
phase('Disprove')
const v = await agent(`Try to disprove each finding below about \`git diff ${range}\` in this repository. Read the code and the spec, and reproduce where that is cheap, in a temporary folder outside the repository. A finding is refuted only by evidence: the code already handles it, the scenario cannot happen, or a fact is wrong. Correct the severity if it is off, and give the id of the finding it duplicates, if any. Return one verdict for every id. Read-only; do not spawn agents.\n\n${JSON.stringify(all)}`,
  { label: 'disprove', phase: 'Disprove', agentType: 'reviewer', schema: { type: 'object', required: ['verdicts'], properties: { verdicts: { type: 'array', items: {
    type: 'object', required: ['id', 'refuted', 'evidence', 'severity'], properties: { id: { type: 'integer' }, refuted: { type: 'boolean' },
      evidence: { type: 'string' }, severity: { enum: ['critical', 'important', 'minor'] }, duplicateOf: { type: 'integer' } } } } } } })
const verdict = new Map((v ? v.verdicts : []).map(x => [x.id, x]))
const pick = test => all.filter(f => test(verdict.get(f.id))).map(f => ({ ...f, ...verdict.get(f.id) }))
return { milestone, range, missing, coverage,
  confirmed: pick(x => x && !x.refuted && x.duplicateOf === undefined),
  duplicates: pick(x => x && !x.refuted && x.duplicateOf !== undefined).map(f => ({ id: f.id, title: f.title, duplicateOf: f.duplicateOf })),
  rejected: pick(x => x && x.refuted).map(f => ({ title: f.title, evidence: f.evidence })), unverified: pick(x => !x) }
