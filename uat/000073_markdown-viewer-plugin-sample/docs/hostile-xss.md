# Hostile HTML and XSS Probe

<script>alert("block-script")</script>

<style>body { color: red; background: #000; }</style>

<iframe src="https://evil.example/frame"></iframe>

Inline <span style="color:red">hi</span> with <font color="#ff0000">font</font>.

Unsafe links: [bad-js](javascript:alert(1)) and [ctrl-js](<java	script:alert(1)>) and [bad-data](data:text/html,boom).

Unsafe image: ![blocked-img](javascript:alert(1)).
