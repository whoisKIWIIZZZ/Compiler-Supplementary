
#let heiti(body) = text(font: ("TeX Gyre Heros", "FandolHei"), body)
#let kaishu(body) = text(font: (latin, "FandolKai"), body)
#let fangsong(body) = text(font: (latin, "FandolFang R"), body)
#let mono(body) = box(text(font: "Latin Modern Mono", size: 1.088em, body))

#let image-text(img, body, width: 46%, gutter: 1.4em) = grid(
  columns: (width, 1fr),
  gutter: gutter,
  align: (center, left),
  img,
  body,
)

// 本模板的配置；改这里即可调整版式
#let latin = "TeX Gyre Pagella"
#let cjk = "FandolSong"
#let accent = rgb("#2f5d8a")
#let math-font = "TeX Gyre Pagella Math"
#let body-size = 11pt
#let line-leading = 1em
#let first-indent = 2em
#let page-margin = (x: 2.5cm, y: 2.5cm)
#let page-numbering = "1"
#let page-number-align = center
#let heading-numbering = "1.1"
#let heading-font = (latin, "FandolHei")
#let heading-color = rgb("#1f2937")
#let table-center = true
#let table-size = none
#let figure-center = true
#let callout-radius = 3pt
#let callout-border = "left"
#let callout-fill = "light"
#let theorem-color = rgb("#356a99")
#let theorem-style = "bar"
#let theorem-numbering = "continuous"
#let proof-style = "box"
#let qed = $square.stroked$
#let theorem-counter = counter("theorem")
#let slide-title-style = "line"
#let slide-title-align = left
#let title-slide-style = "center"
// 提示框：颜色、圆角、边框位置与填充浓度都由 prem.typ 顶部的配置决定
#let callout(accent, title: none, body) = {
  let fill = if callout-fill == "none" {
    none
  } else if callout-fill == "medium" {
    accent.lighten(88%)
  } else {
    accent.lighten(94%)
  }
  let stroke = if callout-border == "left" {
    (left: 2.5pt + accent)
  } else if callout-border == "all" {
    1pt + accent
  } else {
    none
  }
  block(
    width: 100%,
    inset: (x: 1em, y: 0.7em),
    radius: callout-radius,
    fill: fill,
    stroke: stroke,
    breakable: false,
    above: 1em,
    below: 1em,
  )[
    #set par(first-line-indent: 0pt, spacing: 0.7em)
    #if title != none [
      #text(size: 0.95em, weight: "bold", fill: accent.darken(15%))[#title]
      #parbreak()
    ]
    #body
  ]
}
#let note(body, title: [注]) = callout(rgb("#356a99"), title: title, body)
#let tip(body, title: [技巧]) = callout(rgb("#3f7a5a"), title: title, body)
#let warn(body, title: [注意]) = callout(rgb("#a5662b"), title: title, body)

// 定理类环境共用一个计数器，编号方式与外观由配置决定
#let theorem-number = context {
  let n = theorem-counter.get().first()
  let sec = counter(heading).get()
  if theorem-numbering == "section" and sec.len() > 0 {
    numbering("1.1", sec.first(), n)
  } else {
    numbering("1", n)
  }
}

#let theorem-fill = if theorem-style == "bar" {
  theorem-color.lighten(94%)
} else {
  none
}

#let theorem-stroke = if theorem-style == "bar" {
  (left: 2pt + theorem-color)
} else if theorem-style == "line" {
  (top: 0.8pt + theorem-color, bottom: 0.8pt + theorem-color)
} else {
  none
}

#let theorem-inset = if theorem-style == "plain" {
  (x: 0em, y: 0.4em)
} else {
  (x: 0.9em, y: 0.6em)
}

#let theorem-block(kind, body, title: none) = block(
  width: 100%,
  inset: theorem-inset,
  radius: 3pt,
  fill: theorem-fill,
  stroke: theorem-stroke,
  breakable: false,
  above: 0.9em,
  below: 0.9em,
)[
  #set par(first-line-indent: 0pt, spacing: 0.6em)
  #theorem-counter.step()
  #text(weight: "bold", fill: theorem-color)[#kind #theorem-number#if title != none [（#title）]]
  #parbreak()
  #body
]

#let theorem(body, title: none) = theorem-block("定理", body, title: title)
#let lemma(body, title: none) = theorem-block("引理", body, title: title)
#let corollary(body, title: none) = theorem-block("推论", body, title: title)
#let definition(body, title: none) = theorem-block("定义", body, title: title)

#let proof-fill = if proof-style == "box" { luma(248) } else { none }
#let proof-stroke = if proof-style == "box" { (left: 1.5pt + luma(170)) } else { none }

#let proof(body) = block(
  width: 100%,
  inset: (x: 0.9em, y: 0.6em),
  radius: 3pt,
  fill: proof-fill,
  stroke: proof-stroke,
  breakable: false,
  above: 0.8em,
  below: 1em,
)[
  #set par(first-line-indent: 0pt, spacing: 0.6em)
  #text(weight: "bold")[证明.] #body #if qed != none [#h(1fr) #qed]
]


// 标题页：对应 \maketitle，标题 \LARGE 加粗，作者与日期 \normalsize
#let cover(title: [], subtitle: none, author: none, date: none) = align(center)[
  #set par(spacing: 0pt)
  #v(4.2em)
  #text(size: 17.28pt, weight: "bold")[#title]
  #if subtitle != none [
    #v(16.7pt)
    #text(size: 17.28pt, weight: "bold")[#subtitle]
  ]
  #if author != none [
    #v(24.8pt)
    #text(size: 11pt)[#author]
  ]
  #if date != none [
    #v(if author != none { 9pt } else { 24.8pt })
    #text(size: 11pt)[#date]
  ]
]

// 摘要：左右各缩进 2.5em，10pt，标题居中加粗
#let abstract-block(body) = block(
  inset: (left: 2.5em, right: 2.5em),
  above: 3.18em,
  below: 1.2em,
)[
  #align(center)[#text(size: 10pt, weight: "bold")[摘要]]
  #v(5.5pt)
  #block[
    #set text(size: 10pt)
    #set par(leading: 0.76em, spacing: 0.76em)
    #body
  ]
]


#let conf(body) = {
  set page(paper: "a4", margin: page-margin, numbering: page-numbering, number-align: page-number-align)
  set text(font: (latin, cjk), size: body-size, lang: "zh", region: "cn")
  set par(
    justify: true,
    leading: line-leading,
    spacing: line-leading,
    first-line-indent: (amount: first-indent, all: true),
  )
  set list(indent: 2em, spacing: 0.55em)
  set enum(indent: 2em, spacing: 0.55em)

  set heading(numbering: heading-numbering)
  show heading: it => {
    if it.level == 1 { theorem-counter.update(0) }
    let (size, above, below) = if it.level == 1 {
      (14.4pt, 1.83em, 1.25em)
    } else if it.level == 2 {
      (12pt, 1.3em, 1.23em)
    } else {
      (11pt, 1.1em, 0.55em)
    }
    let num = if it.numbering != none {
      numbering(it.numbering, ..counter(heading).at(it.location())) + h(1em)
    }
    block(above: above, below: below, sticky: true)[
      #set par(first-line-indent: 0pt)
      #text(font: heading-font, size: size, weight: "bold", fill: heading-color)[#num#it.body]
    ]
  }

  show math.equation: set text(font: math-font)
  show math.equation.where(block: true): set block(above: 10pt, below: 10pt)

  show table: it => {
    let body = if table-size != none { text(size: table-size, it) } else { it }
    if table-center { align(center, body) } else { body }
  }
  if figure-center {
    show figure: set align(center)
    show figure.caption: it => align(center, it)
    show image: it => align(center, it)
  }

  show emph: it => text(font: (latin, "FandolKai"), style: "italic", it.body)

  body
}
