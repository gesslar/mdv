---
title: Front Matter
description: Every kind of value the Properties panel shows, from plain text to objects inside objects.
date: 2026-12-17
draft: false
tags: [mdv, properties, yaml]
summary: |
  Text over several lines
  keeps its line breaks.
sidebar:
  order: 3
  label: Front matter
  badge: {text: New, variant: tip}
authors:
  - name: Ada
    url: https://example.com/ada
  - name: Grace
    links:
      site: https://example.com/grace
      mastodon: "@grace@example.social"
---

# Front Matter

The block between the two `---` lines at the top of this file is front matter.
mdv shows it as the Properties panel above this heading instead of as text.

Open the panel by clicking its first line. Plain values sit in two columns:
text, a date, a list on one line, and text over several lines.

`sidebar` and `authors` hold values of their own, so each is a branch with an
arrow and a count. Click one to open it:

- `sidebar` is an object. Its plain values are listed inside it, and `badge`,
  an object written on one line, is a branch of its own.
- `authors` is a list of objects. Each item is a branch, named by its first
  value. Grace's `links` is an object inside an item.

What is open stays open when the file changes and mdv reads it again.
