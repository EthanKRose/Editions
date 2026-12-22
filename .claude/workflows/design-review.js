export const meta = {
  name: 'design-review',
  description: 'Three reviewers attack docs/SPEC.md independently; a fourth merges and ranks the findings',
  phases: [{ title: 'Attack' }, { title: 'Merge' }],
}
const FINDINGS = { type: 'object', required: ['findings', 'checked'], properties: {
  checked: { type: 'string', description: 'What was examined and found sound, in under 80 words' },
  findings: { type: 'array', maxItems: 10, items: { type: 'object',
    required: ['title', 'section', 'severity', 'scenario', 'fix'], properties: {
      title: { type: 'string' }, section: { type: 'string', description: 'SPEC section number' },
      severity: { enum: ['critical', 'important', 'minor'] },
      scenario: { type: 'string', description: 'Concrete document and steps, traced through the spec as written, to the wrong result' },
      fix: { type: 'string', description: 'The smallest change to the spec that solves it' } } } } } }
const RULES = `Attack the design in docs/SPEC.md. Read sections 1 to 6 and your focus sections; the build brief is .claude/BRIEF.local.md. There is no source code yet; spikes/README.md has measured results.
Trace concrete documents and edit sequences step by step through the rules exactly as written, and report where the result is wrong, undefined, contradictory, or needs a rewrite in a later milestone. Report only what you could trace, not general worries, style, or missing nice-to-haves. Section 16 lists known weak points: do not repeat one unless you add a concrete failure or a fix. Most serious first. Do not modify any files and do not spawn agents.`
const FOCUS = [
  ['model', 'Focus: the model, transactions, undo, anchors, revisions (sections 4 to 6). Try split and join with anchors at the edges, undo after deletes that cover several anchors, tracked deletes across paragraphs and tables, accept and reject with several authors, nested wrappers, fields, IME composition, and paste.'],
  ['layout', 'Focus: layout (section 7) and performance (section 12). Try a footnote inside a column next to a wrapped image, a note whose reference moves to the next page, rows taller than a page, nested tables, balanced columns with notes, floats anchored after their own text, page-count fields in headers, checkpoint completeness, termination, and an edit during background layout.'],
  ['docx', 'Focus: file mapping and safety (section 8), and reliability (section 11). Check the mapping against the OOXML rules you know: schema child order, relationships and content types, ids, revision and field markup that crosses paragraphs, mc:AlternateContent, strict files, and edits next to or across opaque content. Then attack the limits, atomic save on all three systems, autosave and recovery, and the claim that the user is warned before loss.'],
]
phase('Attack')
const found = await parallel(FOCUS.map(([key, text]) => () =>
  agent(`${RULES}\n${text}`, { label: `attack:${key}`, phase: 'Attack', schema: FINDINGS }).then(r => r && { key, ...r })))
const ok = found.filter(Boolean)
if (ok.length < FOCUS.length) log(`Missing reviewers: ${FOCUS.map(f => f[0]).filter(k => !ok.some(r => r.key === k)).join(', ')}`)
phase('Merge')
const merged = await agent(`Three reviewers attacked docs/SPEC.md independently. Merge their findings: join duplicates, check each one against the actual text of the spec, and try to disprove it. A finding is rejected only if the spec already handles it, the scenario is impossible, or a fact in it is wrong; give that reason. Rank the confirmed ones by harm times likelihood, and point out fixes that conflict with each other. Do not modify any files and do not spawn agents.\n\n${JSON.stringify(ok)}`,
  { label: 'merge', phase: 'Merge', schema: { type: 'object', required: ['confirmed', 'rejected', 'conflicts'], properties: {
    confirmed: { type: 'array', items: FINDINGS.properties.findings.items },
    rejected: { type: 'array', items: { type: 'object', required: ['title', 'reason'], properties: { title: { type: 'string' }, reason: { type: 'string' } } } },
    conflicts: { type: 'array', items: { type: 'string' } } } } })
return { reviewers: ok.map(r => ({ key: r.key, count: r.findings.length, checked: r.checked })), result: merged, raw: merged ? undefined : ok }
