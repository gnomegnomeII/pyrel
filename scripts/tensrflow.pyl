import tensrflow as tf

seed(9)

A = [[1.0, 2.0], [3.0, 4.0]]
B = [[5.0, 6.0], [7.0, 8.0]]

assert(tf.shape(A) == [2, 2])
assert(tf.add(A, B) == [[6.0, 8.0], [10.0, 12.0]])
assert(tf.sub(A, B) == [[-4.0, -4.0], [-4.0, -4.0]])
assert(tf.scale(A, 2.0) == [[2.0, 4.0], [6.0, 8.0]])
assert(tf.matmul(A, B) == [[19.0, 22.0], [43.0, 50.0]])
assert(tf.transpose(A) == [[1.0, 3.0], [2.0, 4.0]])
assert(tf.dot([1.0, 2.0], [3.0, 4.0]) == 11.0)
assert(tf.flatten(A) == [1.0, 2.0, 3.0, 4.0])
assert(tf.sigmoid(0.0) == 0.5)
assert(tf.relu(-3.0) == 0.0)
assert(tf.relu(3.0) == 3.0)

X = [[1.0], [2.0], [3.0], [4.0]]
y = [3.0, 5.0, 7.0, 9.0]
model = tf.train(X, y, 300, 0.05)
predictions = tf.predict(X, model[0], model[1])
assert(tf.mse(y, predictions) < 0.01)
print("tensrFlow ok")
