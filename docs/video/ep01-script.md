# Episode 01 script: "Why I'm hacking a twelve year old BlackBerry"

## Context
Read aloud script for video one of the q20-android series. Answers "why bother", sets expectations, places the project between new QWERTY phones and the Zinwa Q25 board swap, explains how QNX, BB10 and Android were connected, shows progress so far, names the goal (Signal).
About 2000 spoken words, roughly 13 to 15 minutes at a calm pace. Lines in `[brackets]` are visual / B roll notes, not spoken. Fact check table at the end with sources.


---

## 0. Cold open (0:00 to 0:40)

[Extreme close-up: BlackBerry Classic. Screen lights up. Android calculator opens. Quick shots of tapping, scrolling, physical keyboard.]

I got Android running on a twelve-year-old BlackBerry.

[Cut to black. Intro music + animated NeatNet title card.]

[Back to talking head. Hold up the Classic.]

Well... not exactly.

It's still running its original operating system. It's still the original hardware. And Android is basically a guest that I've managed to sneak into the building.

And that's actually the interesting part.

`[Title card: WHY I'M HACKING A TWELVE YEAR OLD BLACKBERRY]`

## 1. The honest answer (0:40 to 1:40)
`[Talking head. The Classic next to a current flagship slab.]`

Let's get this out of the way. Taking a phone from 2014 and trying to make it do new things in 2026 does not make sense. Not financially, not practically. If I wanted a working phone I would go and buy one.

So I am not going to pretend there is a business case here. There isn't.

But there are reasons. Four of them. And none of them is "it makes sense".

## 2. Four reasons (1:40 to 4:30)
`[Each word appears on screen as it is spoken.]`

[Talking head. Classic on the desk.]

There are a couple of reasons why I decided to spend my free time doing this.

**First, because it's fun.**

I genuinely enjoy taking things apart, figuring out how they work, and occasionally making them do things they were never supposed to do. There's something quite satisfying about getting one more piece of the puzzle working.

**Second, the engineering challenge.**

This phone runs QNX, a real-time microkernel operating system. Its architecture is quite different from what we're used to working with today.

Android was originally supported through BlackBerry's own runtime, under BlackBerry's control. I'm trying to bring a newer Android runtime into this environment, without having access to any of the original proprietary infrastructure.

It's a pretty interesting engineering problem, to say the least.

**Third, curiosity.**

I've always been interested in how things work under the hood. And BlackBerry 10 is particularly interesting because it was running Android applications long before Android compatibility became something we took for granted.

I wanted to understand how all these pieces actually fitted together. Not just read about it, but get my hands dirty and figure it out myself.

**And fourth, there's something about the hardware itself.**

[Pick up the Classic.]

Look at this thing. It has a dual-core Snapdragon S4 Plus, two gigabytes of RAM and a 720 by 720 display.

Of course, compared to a modern smartphone, that's not particularly impressive. But it's not useless either.

I've already got Android components running on it, applications rendering on the original display, and the physical keyboard sending input into Android.

And that's what I find interesting.

We have this tendency to associate newer hardware with better experiences. But sometimes the experience we're looking for doesn't actually require the latest processor, the biggest screen or another 200-megapixel camera.

Maybe there's still quite a lot we can do with the devices we already have.

And that's something I want to explore with this project.

## 3. What this project is NOT (4:30 to 5:20)
`[Talking head.]`

Now, just to be clear about what we're trying to achieve here.

I'm not trying to turn this into a modern flagship. I'm not expecting it to run every Android application, play the latest games or replace your everyday phone.

That's not really the point.

What interests me is finding out how far I can push this hardware, without replacing the original board or throwing away the operating system it was designed to run.

How much of modern Android can I actually bring to a device like this?

And perhaps more importantly, how much life is still left in hardware that we collectively decided was obsolete more than a decade ago?

## 4. The keyboard is back (5:20 to 7:30)
`[Product shots or review thumbnails, credited. No sponsorship, say so on screen.]`

Now, if all you want is a phone with a physical keyboard, good news. You can actually buy one today. Or at least preorder one.

Unihertz has its Titan series. Clicks has gone from keyboard cases to its own Communicator. Brax is working on the Wink. And then there's the Minimal Phone 2.

But something interesting is happening here.

We've also seen this whole movement towards dumbphones. People deliberately buying less capable devices because they want to spend less time staring at a screen.

And now we have manufacturers bringing back physical keyboards, smaller displays, and claiming that these devices can actually make us more productive.

There is a bit of a contradiction here, isn't there?

Take Clicks, for example. Their demonstrations show some genuinely useful productivity features. But underneath all of that, you still have full Android. All the apps, all the notifications, all the things that keep pulling you back to your phone.

A physical keyboard doesn't necessarily make you more productive. And a smaller screen doesn't automatically make you less distracted.

Personally, two devices have caught my attention.

The Minimal Phone 2, because I like the idea behind it. A genuinely intentional design, with an operating system trying to make the phone a phone again, rather than another portal to an endless stream of content.

And the Brax Wink, because of its focus on privacy, open-source software and giving users more control over their hardware.

Of course, both have their compromises. The Minimal still gives you access to the full Android ecosystem, and Brax is still a project we have to see delivered in the real world.

And that's probably the point.

There is no perfect device. There is always a trade-off.

But at least we're starting to see some alternatives again.

So what is driving this? Is it nostalgia?

Or is it tiredness?

Tiredness of yet another phone that looks exactly like the one from last year. Of another foldable with a lifespan cut in half and a price doubled. Of another glass brick that simply does not fit in the front pocket of your jeans anymore.

Think about how many people moved their phone to the back pocket. Now you know what the back pockets are for.

## 5. The mod scene, and cars (7:30 to 9:15)

`[Zinwa Q25 photos, credited.]`

There is another interesting direction: taking old devices and giving them new hardware.

And this exact phone is a good example.

A company called Zinwa took the BlackBerry Classic, kept the original shell, screen and keyboard, but replaced the board inside. They call it the Q25.

You get a MediaTek Helio G99, twelve gigabytes of RAM, 256 gigabytes of storage, USB-C and modern Android. Around 400 dollars for the complete device, or a cheaper kit if you already own a Classic and want to do the swap yourself.

And honestly, I think that's pretty cool. You keep the design and the physical experience of the BlackBerry, but underneath, it's essentially a new phone.

`[Cut to a garage, or a car on screen.]`

I sometimes think about this in terms of cars.

Some people just buy a new car. Nothing wrong with that.

Others take an older car and start replacing things. New engine, new interior, modern electronics. They keep the original body, but rebuild everything underneath.

And then there are people who want to keep the original machine running. They want to understand how it works, maintain it, repair it and maybe improve a few things along the way.

That's probably where I fit in.

I'm not replacing the board. I'm not putting Android on top of a new platform. I want to see what I can do with the original hardware, the original QNX system, a laptop and a lot of patience.

## 6. How it worked back then (9:15 to 11:15)

`[Animated diagram, three layers stacking up: QNX, BlackBerry 10, Android runtime.]`

To understand what I'm trying to do, it's worth looking at how Android apps worked on this phone in the first place.

At the bottom, you have QNX. It's a microkernel operating system. Rather than putting everything inside one big kernel, it keeps the core relatively small and runs things like drivers and other system services separately.

Different parts of the system communicate through messages. That architecture is one of the reasons QNX found its way into cars, medical equipment and industrial systems.

BlackBerry acquired QNX in 2010, and it became the foundation for BlackBerry 10.

`[Highlight second layer.]`

On top of QNX sits BlackBerry 10 itself. That's the interface you interact with: Cascades, the app manager, the swipe gestures and all the things that made BB10 feel different from Android or iOS.

`[Highlight third layer.]`

But there was another layer.

BlackBerry included its own Android runtime. On this phone, that runtime was based on Android 4.3, Jelly Bean, introduced with BlackBerry 10.3.

Android applications were repackaged into BlackBerry's own format and ran inside a sandbox. There were no Google services, and you didn't have the Play Store. BlackBerry World was the place to get your apps.

`[Highlight the Android box as a small guest inside the QNX box.]`

So Android was never really the host on this phone. It was a guest. A tenant living inside QNX's house, under BlackBerry's rules.

And that's what makes this project interesting to me.

The basic idea of running Android applications on QNX was already there. I'm trying to build a newer version of that bridge myself, without the original BlackBerry infrastructure.

## 7. What I have done so far (11:15 to 13:45)

`[Montage, one shot per milestone, date on screen.]`

I started working on this in September.

The first thing I needed was a build environment. The toolchain for this device is old, so I put everything inside Docker and run it on my Mac.

Then came the big part: getting ART, the Android runtime from Android 6 Marshmallow, running on QNX.

ART was built for Linux. QNX is a different operating system, with different expectations. So a lot of the work was figuring out where those assumptions broke and making the two systems understand each other.

`[Terminal: "Hello from ART 6 on QNX! gc ok".]`

Eventually, I got my first successful output:

"Hello from ART 6 on QNX."

It took a few bug fixes to get there. One of my favourites involved the garbage collector — the part responsible for cleaning up memory. It was actually wiping its own heap.

A rather unfortunate misunderstanding of what it was supposed to clean up.

`[Show relevant code or terminal output.]`

After that, I needed more control over the device. I got root access and made it persistent across reboots. I'll leave the details for another episode; they're documented in the project.

Then came the pixels.

Android expects a window system that simply doesn't exist on this phone. So I had to build a small compositor of my own.

The idea is fairly simple: Android draws a frame, my code takes that frame and puts it on the actual display. Touch events go the other way, from the phone's screen back into Android.

`[Calculator demo, live taps.]`

On November sixth, I got the stock Android calculator running on the original display.

Not a mock-up. Not an application rewritten for BlackBerry. An Android application running through the runtime I had ported.

The next day, I got NotePad running. It's one of the classic Android sample applications, with that old Holo interface and a real SQLite database behind it.

Then came menus, dialogs and a few more pieces of the interface.

And on November eighth, this.

`[Typing on the physical keyboard, text appearing in an Android text field.]`

The physical BlackBerry keyboard, typing directly into an Android text field.

That's a small thing on the surface, but it was a pretty satisfying milestone.

I call the component that makes Android think it has a window system "the facade".

It's a bit like a film set. From the front, everything looks familiar. Behind the scenes, it's QNX, my compositor and quite a bit of duct tape.

## 8. The goal (13:45 to 14:45)

`[Talking head, phone in hand.]`

So, where do I want to take this?

The goal, at least for now, is Signal.

I'd love to get a modern private messenger running on this device. And that's a much bigger challenge than getting a calculator on screen.

There is networking, notifications, cryptography, background processing and all the other things a real application depends on.

There is still a lot to figure out.

And once the basic pieces are working, I'd also like to experiment with the interface. Maybe give the Android environment a look of its own, something that feels a little more at home on a BlackBerry.

Will it take weeks? Months? A year?

I honestly don't know. I might hit a wall, or break something badly enough that I have to start over.

But that's part of the project. I'm figuring it out as I go, and documenting the process along the way.

## 9. Outro (14:45 to 15:15)

`[Wide shot. Phone on desk, screen on.]`

If this kind of project interests you, subscribe and follow along.

The code is open source on GitHub. I'll put the link in the description, together with the project notes and everything I've learned so far.

In the next episode, I'll take a closer look at **[pick one: how QNX works / the garbage collector bug / getting the first pixels on screen]**.

See you there.
